// ============================================================
// src/main.cpp
// Firmware ESP32 – Fábrica Moldes 3D / Corazones Sintéticos
// Template unificado: OP003 | OP005 | OP006 | OP009
// Versión: 1.2  |  Fecha: 2026-02-18
// ============================================================

// ── Includes del sistema ─────────────────────────────────────
#include <Arduino.h>
#include <cstring>
#include <cstdio>
#include <cstdint>
#include <algorithm>       // std::min, std::max

// ── Librerías de red y protocolo ─────────────────────────────
#include <WiFi.h>
#include <WiFiManager.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>
#include <WebServer.h>
#include <ElegantOTA.h>

// ── Hardware / periféricos ───────────────────────────────────
#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <Keypad.h>
#include <LittleFS.h>
#include <esp_task_wdt.h>

// ── Sensor temperatura (condicional) ─────────────────────────
#if HAS_TEMP && defined(USE_DS18B20) && USE_DS18B20
  #include <OneWire.h>
  #include <DallasTemperature.h>
#endif

// ── PID (condicional) ────────────────────────────────────────
#if HAS_PID
  #include <QuickPID.h>
#endif

// ── Headers del proyecto ─────────────────────────────────────
#include "config.h"
#include "pins.h"
#include "functions.h"

// ─────────────────────────────────────────────────────────────
//  VARIABLES GLOBALES
// ─────────────────────────────────────────────────────────────

// Estado
MachineState  g_state        = MachineState::IDLE;
volatile bool g_emergency    = false;
char          g_sn[32]       = "";
char          g_op_activa[8] = MACHINE_ID;
uint8_t       g_ciclo_actual = 0;
uint8_t       g_ciclo_total  = 0;
uint8_t       g_fase_actual  = 1;

// Consumibles / sensor
float g_naoh_kg_acum  = 0.0f;
float g_pla_kg_pieza  = 0.0f;
float g_temp_actual   = 0.0f;
float g_temp_setpoint = TEMP_SP_DEFAULT;
float g_pid_output    = 0.0f;

// Receta en memoria RAM
Receta g_receta;

// Timers no bloqueantes
static uint32_t t_heartbeat  = 0;
static uint32_t t_telemetry  = 0;
static uint32_t t_lcd_upd    = 0;

// Teclado – buffer de entrada SN
static String   g_kp_buf     = "";
static bool     g_sn_ready   = false;

// ─────────────────────────────────────────────────────────────
//  OBJETOS DE LIBRERÍA
// ─────────────────────────────────────────────────────────────
WiFiClient    wifiClient;
PubSubClient  mqttClient(wifiClient);
WebServer     otaServer(OTA_HTTP_PORT);
LiquidCrystal_I2C lcd(LCD_ADDR, LCD_COLS, LCD_ROWS);

// Teclado 4×4
static const byte KP_ROWS = 4;
static const byte KP_COLS = 4;
static char keymap[KP_ROWS][KP_COLS] = {
    {'1','2','3','A'},
    {'4','5','6','B'},
    {'7','8','9','C'},
    {'*','0','#','D'}
};
static byte rowPins[KP_ROWS] = {KP_ROW0, KP_ROW1, KP_ROW2, KP_ROW3};
static byte colPins[KP_COLS] = {KP_COL0, KP_COL1, KP_COL2, KP_COL3};
Keypad keypad(makeKeymap(keymap), rowPins, colPins, KP_ROWS, KP_COLS);

// Sensor temperatura DS18B20
#if HAS_TEMP && defined(USE_DS18B20) && USE_DS18B20
  OneWire           oneWire(PIN_TEMP_SENSOR);
  DallasTemperature ds18b20(&oneWire);
#endif

// PID QuickPID (solo OP006)
#if HAS_PID
  QuickPID pid(&g_temp_actual, &g_pid_output, &g_temp_setpoint,
               PID_KP, PID_KI, PID_KD,
               QuickPID::pMode::pOnError,
               QuickPID::dMode::dOnMeas,
               QuickPID::iAwMode::iAwClamp,
               QuickPID::Action::direct);
  static uint32_t t_pid = 0;
#endif

// MQTT – backoff de reconexión
static uint32_t mqtt_reconnect_delay = 1000UL;
static uint32_t t_mqtt_attempt       = 0;

// LEDs – parpadeo
static uint32_t t_led_blink   = 0;
static bool     led_blink_st  = false;
static uint32_t t_builtin_led = 0;

// ─────────────────────────────────────────────────────────────
//  FORWARD DECLARATIONS internas (no en functions.h)
// ─────────────────────────────────────────────────────────────
static void receta_from_json(JsonObjectConst obj, Receta& r);

// =============================================================
//  S E T U P
// =============================================================
void setup() {
    Serial.begin(115200);
    delay(300);
    DBGLN("\n========================================");
    DBGF(" Fabrica Moldes 3D  |  %s  |  v1.2\n", MACHINE_ID);
    DBGLN("========================================\n");

    // ── Watchdog ─────────────────────────────────────────────
    esp_task_wdt_init(WATCHDOG_TIMEOUT_S, true);
    esp_task_wdt_add(NULL);

    // ── Pines ────────────────────────────────────────────────
    init_pins();

    // ── LCD ──────────────────────────────────────────────────
    lcd_init();
    lcd.setCursor(0,0); lcd.print("Fabrica Moldes 3D   ");
    lcd.setCursor(0,1); lcd.print(MACHINE_ID "  " MACHINE_NAME "    ");
    lcd.setCursor(0,2); lcd.print("Iniciando...        ");

    // ── LittleFS ─────────────────────────────────────────────
    if (!fs_init()) {
        lcd_show_alarm("ERROR LittleFS!");
        DBGLN("[FS] ERROR: no se pudo montar LittleFS");
    } else {
        fs_load_receta(g_receta);
        fs_load_state();
    }

    // ── WiFiManager – captive portal ─────────────────────────
    WiFiManager wm;
    wm.setConfigPortalTimeout(WM_TIMEOUT_S);
    wm.setConnectTimeout(20);
    lcd.setCursor(0,2); lcd.print("Conectando WiFi...  ");
    if (!wm.autoConnect(WM_AP_NAME, WM_AP_PASS)) {
        DBGLN("[WiFi] Timeout captive portal, reiniciando...");
        lcd_show_alarm("WiFi TIMEOUT");
        delay(2000);
        ESP.restart();
    }
    DBGF("[WiFi] IP: %s  RSSI: %d dBm\n",
         WiFi.localIP().toString().c_str(), WiFi.RSSI());
    lcd.setCursor(0,2); lcd.print("WiFi OK             ");
    lcd.setCursor(0,3);
    lcd.printf("%-20s", WiFi.localIP().toString().c_str());
    delay(800);

    // ── OTA via ElegantOTA ───────────────────────────────────
    ElegantOTA.begin(&otaServer, OTA_HTTP_USER, OTA_HTTP_PASS);
    otaServer.begin();
    DBGF("[OTA] http://%s/update  user:%s\n",
         WiFi.localIP().toString().c_str(), OTA_HTTP_USER);

    // ── MQTT ─────────────────────────────────────────────────
    mqtt_setup();

    // ── PWM bomba ─────────────────────────────────────────────
#if HAS_BOMBA_PWM
    ledcSetup(PWM_CHANNEL, PWM_FREQ_HZ, PWM_RESOLUTION);
    ledcAttachPin(PIN_BOMBA_PWM, PWM_CHANNEL);
    ledcWrite(PWM_CHANNEL, 0);
    DBGLN("[PWM] Bomba configurada");
#endif

    // ── Sensor DS18B20 ────────────────────────────────────────
#if HAS_TEMP && defined(USE_DS18B20) && USE_DS18B20
    ds18b20.begin();
    DBGF("[TEMP] DS18B20: %d sensores encontrados\n",
         ds18b20.getDeviceCount());
#endif

    // ── PID ──────────────────────────────────────────────────
#if HAS_PID
    pid.SetOutputLimits(PID_OUT_MIN, PID_OUT_MAX);
    pid.SetSampleTimeUs((uint32_t)PID_SAMPLE_MS * 1000UL);
    pid.SetMode(QuickPID::Control::manual);
    DBGF("[PID] Kp=%.2f Ki=%.2f Kd=%.2f SP=%.1f°C\n",
         PID_KP, PID_KI, PID_KD, g_temp_setpoint);
#endif

    // ── Interrupción emergencia (NC → activo en FALLING) ─────
    attachInterrupt(
        digitalPinToInterrupt(PIN_BTN_EMERG),
        []() IRAM_ATTR { g_emergency = true; },
        FALLING
    );

    led_set_state(MachineState::IDLE);
    lcd_show_status();
    DBGLN("[SETUP] Listo. Esperando orden de fabricacion.\n");
}

// =============================================================
//  L O O P
// =============================================================
void loop() {
    esp_task_wdt_reset();

    // ── OTA ──────────────────────────────────────────────────
    otaServer.handleClient();
    ElegantOTA.loop();

    // ── MQTT ─────────────────────────────────────────────────
    mqtt_loop();

    // ── Teclado ───────────────────────────────────────────────
    keypad_handle();

    // ── Emergencia (ISR o botón físico) ──────────────────────
    if (g_emergency && g_state != MachineState::EMERGENCY) {
        cmd_emergency();
    }

    // ── PID + temperatura ────────────────────────────────────
#if HAS_TEMP
    static uint32_t t_temp_read = 0;
    if (millis() - t_temp_read >= (uint32_t)PID_SAMPLE_MS) {
        t_temp_read = millis();
        g_temp_actual = read_temperature();
#if HAS_PID
        if (g_state == MachineState::RUNNING) {
            pid.Compute();
            // Calefactor ON/OFF según salida PID (bang-bang con histéresis)
            set_calefactor(g_pid_output > 50.0f);
#if defined(PIN_LED_TEMP_OK) && PIN_LED_TEMP_OK >= 0
            bool at_sp = (g_temp_actual >= g_temp_setpoint - 2.0f);
            digitalWrite(PIN_LED_TEMP_OK, at_sp ? HIGH : LOW);
#endif
        }
#endif
    }
#endif

    // ── Heartbeat ─────────────────────────────────────────────
    if (millis() - t_heartbeat >= HEARTBEAT_INTERVAL_MS) {
        t_heartbeat = millis();
        mqtt_publish_heartbeat();
    }

    // ── Telemetría ────────────────────────────────────────────
    if (millis() - t_telemetry >= TELEMETRY_INTERVAL_MS) {
        t_telemetry = millis();
        if (g_state == MachineState::RUNNING ||
            g_state == MachineState::WAITING_OP) {
            mqtt_publish_telemetry();
        }
    }

    // ── Máquina de estados ────────────────────────────────────
    state_machine_run();

    // ── LCD actualización periódica ───────────────────────────
    if (millis() - t_lcd_upd >= LCD_REFRESH_MS) {
        t_lcd_upd = millis();
        lcd_show_status();
    }

    // ── LEDs animación ────────────────────────────────────────
    led_update();
}

// =============================================================
//  INICIALIZACIÓN DE PINES
// =============================================================
void init_pins() {
    // Helper lambda para inicializar relés (activo LOW → HIGH = apagado)
    auto init_relay = [](int pin) {
        if (pin >= 0) {
            pinMode(pin, OUTPUT);
            digitalWrite(pin, HIGH); // apagado seguro
        }
    };
    // Helper para LEDs
    auto init_led = [](int pin) {
        if (pin >= 0) {
            pinMode(pin, OUTPUT);
            digitalWrite(pin, LOW);
        }
    };
    // Helper para entradas con pull-up interno
    auto init_btn = [](int pin) {
        if (pin >= 0) pinMode(pin, INPUT_PULLUP);
    };

    // Relés / actuadores
    init_relay(PIN_VALV_1);      init_relay(PIN_VALV_2);
    init_relay(PIN_VALV_3);      init_relay(PIN_VALV_4);
    init_relay(PIN_AIRE);        init_relay(PIN_ULTRASONIDOS);
    init_relay(PIN_VENTURI);     init_relay(PIN_VALV_CALOR);
    init_relay(PIN_VALV_PURGA);  init_relay(PIN_CALEFACTOR);
    init_relay(PIN_VALV_CAMPANA);
    init_relay(PIN_LUZ_OPERARIO);
    init_relay(PIN_BOMBA_LLENADO);
    // PIN_BOMBA_PWM se configura con ledcSetup en setup()

    // LEDs
    init_led(PIN_LED_ESPERA);
    init_led(PIN_LED_ACTIVO);
    init_led(PIN_LED_ERROR);
    init_led(PIN_LED_TEMP_OK);
    init_led(PIN_BUILTIN_LED);

    // Botones
    init_btn(PIN_BTN_FASE);
    init_btn(PIN_BTN_EMERG);
    init_btn(PIN_BTN_CICLO);
#if defined(PIN_BTN_LLENADO) && PIN_BTN_LLENADO >= 0
    init_btn(PIN_BTN_LLENADO);
#endif

    // I2C
    Wire.begin(PIN_SDA, PIN_SCL);

    DBGLN("[PINS] Inicializados");
}

// =============================================================
//  LITTLEFS
// =============================================================
bool fs_init() {
    if (!LittleFS.begin(true)) {
        DBGLN("[FS] Error al montar. Formateando...");
        LittleFS.format();
        return LittleFS.begin(false);
    }
    DBGLN("[FS] LittleFS OK");
    return true;
}

// Serializar receta a JSON y guardar en flash
bool fs_save_receta(const Receta& r) {
    File f = LittleFS.open(FS_RECETA_FILE, "w");
    if (!f) { DBGLN("[FS] No se pudo abrir receta.json para escritura"); return false; }

    JsonDocument doc;
    doc["receta_id"]    = r.receta_id;
    doc["num_ciclos"]   = r.num_ciclos;
    doc["repeticiones"] = r.repeticiones;
    doc["num_valvulas"] = r.num_valvulas;
    doc["naoh_kg_max"]  = r.naoh_kg_max;
    doc["t_ciclo_h"]    = r.t_ciclo_h;

    JsonArray arr = doc["ciclos"].to<JsonArray>();
    for (uint8_t i = 0; i < r.num_ciclos; i++) {
        const CicloReceta& c = r.ciclos[i];
        JsonObject o = arr.add<JsonObject>();
        o["t_bombeo_s"]  = c.t_bombeo_s;
        o["bomba_pct"]   = c.bomba_pct;
        o["t_aire_s"]    = c.t_aire_s;
        o["t_us_s"]      = c.t_us_s;
        o["temp_sp"]     = c.temp_sp;
        o["t_calor_s"]   = c.t_calor_s;
        o["t_venturi_s"] = c.t_venturi_s;
        o["t_vacio_s"]   = c.t_vacio_s;
        o["n_pulsos"]    = c.n_pulsos;
        o["t_purga_ms"]  = c.t_purga_ms;
        o["us_on"]       = c.us_on;
        o["bomba_on"]    = c.bomba_on;
        o["tipo"]        = c.tipo;
        o["desc"]        = c.desc;
    }
    serializeJson(doc, f);
    f.close();
    DBGF("[FS] Receta '%s' guardada (%d ciclos)\n", r.receta_id, r.num_ciclos);
    return true;
}

// Leer receta desde flash
bool fs_load_receta(Receta& r) {
    if (!LittleFS.exists(FS_RECETA_FILE)) {
        DBGLN("[FS] receta.json no existe, usando defaults");
        return false;
    }
    File f = LittleFS.open(FS_RECETA_FILE, "r");
    if (!f) return false;

    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, f);
    f.close();
    if (err) {
        DBGF("[FS] Error parseando receta.json: %s\n", err.c_str());
        return false;
    }
    receta_from_json(doc.as<JsonObjectConst>(), r);
    DBGF("[FS] Receta cargada: '%s' (%d ciclos)\n", r.receta_id, r.num_ciclos);
    return true;
}

// Guardar estado persistente (NaOH acum, SN, ciclo)
bool fs_save_state() {
    File f = LittleFS.open(FS_STATE_FILE, "w");
    if (!f) return false;
    JsonDocument doc;
    doc["naoh_kg_acum"] = g_naoh_kg_acum;
    doc["sn"]           = g_sn;
    doc["ciclo_actual"] = g_ciclo_actual;
    doc["fase_actual"]  = g_fase_actual;
    serializeJson(doc, f);
    f.close();
    return true;
}

// Recuperar estado tras reinicio
bool fs_load_state() {
    if (!LittleFS.exists(FS_STATE_FILE)) return false;
    File f = LittleFS.open(FS_STATE_FILE, "r");
    if (!f) return false;
    JsonDocument doc;
    if (deserializeJson(doc, f) != DeserializationError::Ok) { f.close(); return false; }
    g_naoh_kg_acum = doc["naoh_kg_acum"] | 0.0f;
    strlcpy(g_sn, doc["sn"] | "", sizeof(g_sn));
    f.close();
    DBGF("[FS] Estado: NaOH=%.3f kg  SN='%s'\n", g_naoh_kg_acum, g_sn);
    return true;
}

// Helper interno: deserializar objeto JSON → struct Receta
static void receta_from_json(JsonObjectConst obj, Receta& r) {
    strlcpy(r.receta_id,  obj["receta_id"]   | "SIN_RECETA", sizeof(r.receta_id));
    r.repeticiones = obj["repeticiones"] | 1;
    r.num_valvulas = obj["num_valvulas"] | 4;
    r.naoh_kg_max  = obj["naoh_kg_max"]  | NAOH_KG_MAX_DEFAULT;
    r.t_ciclo_h    = obj["t_ciclo_h"]    | 4.0f;

    JsonArrayConst arr = obj["ciclos"].as<JsonArrayConst>();
    uint8_t i = 0;
    for (JsonObjectConst c : arr) {
        if (i >= MAX_CICLOS) break;
        r.ciclos[i].t_bombeo_s  = c["t_bombeo_s"]  | 0;
        r.ciclos[i].bomba_pct   = c["bomba_pct"]   | 0;
        r.ciclos[i].t_aire_s    = c["t_aire_s"]    | 0;
        r.ciclos[i].t_us_s      = c["t_us_s"]      | 0;
        r.ciclos[i].temp_sp     = c["temp_sp"]     | TEMP_SP_DEFAULT;
        r.ciclos[i].t_calor_s   = c["t_calor_s"]   | 0;
        r.ciclos[i].t_venturi_s = c["t_venturi_s"] | 0;
        r.ciclos[i].t_vacio_s   = c["t_vacio_s"]   | 0;
        r.ciclos[i].n_pulsos    = c["n_pulsos"]    | 0;
        r.ciclos[i].t_purga_ms  = c["t_purga_ms"]  | 0;
        r.ciclos[i].us_on       = c["us_on"]       | false;
        r.ciclos[i].bomba_on    = c["bomba_on"]    | false;
        strlcpy(r.ciclos[i].tipo, c["tipo"] | "", sizeof(r.ciclos[i].tipo));
        strlcpy(r.ciclos[i].desc, c["desc"] | "", sizeof(r.ciclos[i].desc));
        i++;
    }
    r.num_ciclos = i;
}

// =============================================================
//  MQTT – SETUP
// =============================================================
void mqtt_setup() {
    mqttClient.setServer(MQTT_BROKER, MQTT_PORT);
    mqttClient.setCallback(mqtt_callback);
    mqttClient.setKeepAlive(MQTT_KEEPALIVE_S);
    mqttClient.setBufferSize(MQTT_BUF_SIZE);
    DBGF("[MQTT] Broker: %s:%d\n", MQTT_BROKER, MQTT_PORT);
    mqtt_reconnect();
}

// =============================================================
//  MQTT – LOOP (llamado desde loop() y WAIT_MS)
// =============================================================
void mqtt_loop() {
    if (mqttClient.connected()) {
        mqttClient.loop();
        return;
    }
    uint32_t now = millis();
    if (now - t_mqtt_attempt >= mqtt_reconnect_delay) {
        t_mqtt_attempt = now;
        mqtt_reconnect();
    }
}

// =============================================================
//  MQTT – RECONEXIÓN CON BACKOFF EXPONENCIAL
// =============================================================
void mqtt_reconnect() {
    if (WiFi.status() != WL_CONNECTED) return;

    String clientId = build_client_id();

    // Last Will Testament: publicado automáticamente si se pierde conexión
    const char* lwt_topic   = TOPIC_ALARM;
    const char* lwt_payload = "{\"code\":\"LWT\",\"msg\":\"Conexion perdida\",\"nivel\":\"CRIT\"}";

    bool ok;
    if (strlen(MQTT_USER) > 0) {
        ok = mqttClient.connect(clientId.c_str(),
                                MQTT_USER, MQTT_PASS,
                                lwt_topic, MQTT_QOS, true, lwt_payload);
    } else {
        ok = mqttClient.connect(clientId.c_str(), nullptr, nullptr,
                                lwt_topic, MQTT_QOS, true, lwt_payload);
    }

    if (ok) {
        DBGF("[MQTT] Conectado como '%s'\n", clientId.c_str());
        mqtt_reconnect_delay = 1000UL; // reset backoff

        // Suscripciones
        mqttClient.subscribe(TOPIC_CMD_ALL,     MQTT_QOS);
        mqttClient.subscribe(TOPIC_RECETA_ACTIVA, MQTT_QOS);

        // Publicar presencia
        mqtt_publish_status();
        mqtt_publish_heartbeat();
    } else {
        DBGF("[MQTT] Fallo (rc=%d). Reintento en %lu ms\n",
             mqttClient.state(), mqtt_reconnect_delay);
        // Backoff exponencial con techo
        mqtt_reconnect_delay = std::min(mqtt_reconnect_delay * 2,
                                        MQTT_RECONNECT_MAX_MS);
    }
}

// =============================================================
//  MQTT – PUBLICACIONES
// =============================================================
void mqtt_publish_heartbeat() {
    char buf[256];
    snprintf(buf, sizeof(buf),
        "{\"ts\":%lu,\"uptime_s\":%lu,\"ip\":\"%s\","
        "\"rssi\":%d,\"state\":\"%s\",\"sn\":\"%s\","
        "\"heap\":%lu,\"receta\":\"%s\"}",
        millis(), millis() / 1000UL,
        WiFi.localIP().toString().c_str(),
        WiFi.RSSI(),
        state_str(g_state),
        g_sn,
        (unsigned long)ESP.getFreeHeap(),
        g_receta.receta_id
    );
    mqttClient.publish(TOPIC_HEARTBEAT, buf, false);
}

void mqtt_publish_status() {
    JsonDocument doc;
    doc["estado"]       = state_str(g_state);
    doc["sn"]           = g_sn;
    doc["op"]           = g_op_activa;
    doc["receta_id"]    = g_receta.receta_id;
    doc["ciclo_actual"] = g_ciclo_actual;
    doc["ciclo_total"]  = g_ciclo_total;
    doc["fase"]         = g_fase_actual;
    doc["machine"]      = MACHINE_ID;
    char buf[384];
    serializeJson(doc, buf, sizeof(buf));
    mqttClient.publish(TOPIC_STATUS, buf, true); // retain = true
}

void mqtt_publish_alarm(const char* code, const char* msg, const char* nivel) {
    JsonDocument doc;
    doc["origen"] = MACHINE_ID;
    doc["nivel"]  = nivel;
    doc["code"]   = code;
    doc["msg"]    = msg;
    doc["ts"]     = millis();
    doc["sn"]     = g_sn;
    char buf[256];
    serializeJson(doc, buf, sizeof(buf));
    mqttClient.publish(TOPIC_ALARM,        buf, false);
    mqttClient.publish(TOPIC_SYS_ALERTAS, buf, false);
    DBGF("[ALARM] [%s] %s: %s\n", nivel, code, msg);
}

void mqtt_publish_telemetry() {
    JsonDocument doc;

    // Campos comunes
    doc["machine"]      = MACHINE_ID;
    doc["sn"]           = g_sn;
    doc["ts"]           = millis();
    doc["estado"]       = state_str(g_state);
    doc["ciclo_actual"] = g_ciclo_actual;
    doc["ciclo_total"]  = g_ciclo_total;
    doc["fase"]         = g_fase_actual;

    // Campos específicos OP003
    if (is_op003()) {
        JsonArray valvs = doc["valvulas"].to<JsonArray>();
        valvs.add(relay_is_on(PIN_VALV_1));
        valvs.add(relay_is_on(PIN_VALV_2));
        valvs.add(relay_is_on(PIN_VALV_3));
        valvs.add(relay_is_on(PIN_VALV_4));
        doc["bomba_pct"]    = (int)(ledcRead(PWM_CHANNEL) * 100 / 255);
        doc["aire_on"]      = relay_is_on(PIN_AIRE);
        doc["us_on"]        = relay_is_on(PIN_ULTRASONIDOS);
        doc["naoh_kg_acum"] = g_naoh_kg_acum;
        doc["naoh_pct"]     = (g_receta.naoh_kg_max > 0.0f)
                              ? (int)(g_naoh_kg_acum / g_receta.naoh_kg_max * 100.0f)
                              : 0;
    }

    // Campos específicos OP005
    if (is_op005()) {
        doc["valv_agua_on"] = relay_is_on(PIN_VALV_1);
        doc["valv_acid_on"] = relay_is_on(PIN_VALV_2);
        doc["bomba_pct"]    = (int)(ledcRead(PWM_CHANNEL) * 100 / 255);
        doc["aire_on"]      = relay_is_on(PIN_AIRE);
        doc["us_on"]        = relay_is_on(PIN_ULTRASONIDOS);
    }

    // Campos específicos OP006 / OP010
    if (is_op006()) {
        doc["op"]              = g_op_activa;
        doc["temp_actual"]     = g_temp_actual;
        doc["temp_sp"]         = g_temp_setpoint;
        doc["pid_out"]         = g_pid_output;
        doc["valv_calor_on"]   = relay_is_on(PIN_VALV_CALOR);
        doc["valv_purga_on"]   = relay_is_on(PIN_VALV_PURGA);
        doc["venturi_on"]      = relay_is_on(PIN_VENTURI);
        doc["calefactor_on"]   = relay_is_on(PIN_CALEFACTOR);
    }

    // Campos específicos OP009
    if (is_op009()) {
        doc["temp_acetona"]  = g_temp_actual;
        doc["us_on"]         = relay_is_on(PIN_ULTRASONIDOS);
        doc["bomba_pct"]     = (int)(ledcRead(PWM_CHANNEL) * 100 / 255);
        doc["t_ciclo_h"]     = g_receta.t_ciclo_h;
    }

    char buf[512];
    serializeJson(doc, buf, sizeof(buf));
    mqttClient.publish(TOPIC_TELEMETRY, buf, false);
}

// =============================================================
//  MQTT – CALLBACK (dispatcher de comandos)
// =============================================================
void mqtt_callback(char* topic, byte* payload, unsigned int length) {
    // Copiar y null-terminar el payload
    uint16_t len = (uint16_t)std::min((unsigned int)(MQTT_BUF_SIZE - 1), length);
    char buf[MQTT_BUF_SIZE];
    memcpy(buf, payload, len);
    buf[len] = '\0';

    DBGF("[MQTT↓] %s  |  %s\n", topic, buf);

    // ── Receta activa (retain, puede llegar en boot) ──────────
    if (strcmp(topic, TOPIC_RECETA_ACTIVA) == 0) {
        JsonDocument doc;
        if (deserializeJson(doc, buf) == DeserializationError::Ok)
            cmd_load_receta(doc.as<JsonObjectConst>());
        return;
    }

    // ── Comandos sin cuerpo JSON ──────────────────────────────
    if (strcmp(topic, TOPIC_CMD_STOP)  == 0) { cmd_stop();      return; }
    if (strcmp(topic, TOPIC_CMD_EMERG) == 0) { cmd_emergency(); return; }
    if (strcmp(topic, TOPIC_CMD_CICLO) == 0) { cmd_nuevo_ciclo(); return; }

    // ── Comandos con cuerpo JSON ──────────────────────────────
    JsonDocument doc;
    if (deserializeJson(doc, buf) != DeserializationError::Ok) {
        DBGLN("[MQTT] JSON malformado, descartando");
        return;
    }
    JsonObjectConst obj = doc.as<JsonObjectConst>();

    if (strcmp(topic, TOPIC_CMD_START)   == 0) { cmd_start(obj);       return; }
    if (strcmp(topic, TOPIC_CMD_RECETA)  == 0) { cmd_load_receta(obj); return; }
    if (strcmp(topic, TOPIC_CMD_FASE)    == 0) { cmd_set_fase(obj);    return; }
    if (strcmp(topic, TOPIC_CMD_PID_SP)  == 0) { cmd_set_pid_sp(obj);  return; }
    if (strcmp(topic, TOPIC_CMD_LLENADO) == 0) { cmd_llenado(obj);     return; }

    DBGF("[MQTT] Topic no reconocido: %s\n", topic);
}

// =============================================================
//  COMANDOS
// =============================================================

void cmd_start(JsonObjectConst obj) {
    if (g_state == MachineState::RUNNING) {
        DBGLN("[CMD] START ignorado: máquina ya en marcha");
        return;
    }
    strlcpy(g_sn, obj["sn"] | "SN_MANUAL", sizeof(g_sn));
    strlcpy(g_op_activa, obj["op"] | MACHINE_ID, sizeof(g_op_activa));
    g_pla_kg_pieza = obj["pla_kg"] | 0.0f;

    // OP003: actualizar acumulado NaOH y alertar si saturado
    if (is_op003() && g_pla_kg_pieza > 0.0f) {
        g_naoh_kg_acum += g_pla_kg_pieza;
        fs_save_state();
        float pct = (g_receta.naoh_kg_max > 0.0f)
                    ? g_naoh_kg_acum / g_receta.naoh_kg_max * 100.0f : 0.0f;
        DBGF("[OP003] NaOH acum=%.3f kg (%.0f%%)\n", g_naoh_kg_acum, pct);
        if (g_naoh_kg_acum >= g_receta.naoh_kg_max) {
            mqtt_publish_alarm("NAOH_SATURADO",
                "Solucion NaOH saturada. Preparar nueva.", "WARN");
        }
    }

    g_ciclo_actual = 0;
    g_ciclo_total  = (uint8_t)(g_receta.num_ciclos * g_receta.repeticiones);
    g_fase_actual  = 1;
    g_state        = MachineState::WAITING_OP;
    led_set_state(g_state);
    mqtt_publish_status();
    DBGF("[CMD] START  sn='%s'  op='%s'  pla=%.3fkg\n",
         g_sn, g_op_activa, g_pla_kg_pieza);
}

void cmd_stop() {
    safe_shutdown();
    g_state = MachineState::IDLE;
    g_ciclo_actual = 0;
    led_set_state(g_state);
    mqtt_publish_status();
    fs_save_state();
    DBGLN("[CMD] STOP");
}

void cmd_emergency() {
    g_emergency = true;
    safe_shutdown();
    g_state = MachineState::EMERGENCY;
    led_set_state(MachineState::EMERGENCY);
    lcd_show_alarm("!! EMERGENCIA !!");
    mqtt_publish_alarm("EMERGENCY", "Parada de emergencia activada");
    mqtt_publish_status();
    DBGLN("[CMD] EMERGENCIA – todos actuadores apagados");
    // El sistema queda bloqueado hasta reinicio físico o MQTT reset
}

void cmd_load_receta(JsonObjectConst obj) {
    receta_from_json(obj, g_receta);
    fs_save_receta(g_receta);
    DBGF("[CMD] Receta cargada: '%s'  ciclos=%d  rep=%d\n",
         g_receta.receta_id, g_receta.num_ciclos, g_receta.repeticiones);
    // Actualizar totales si ya hay una orden en curso
    if (g_state != MachineState::IDLE) {
        g_ciclo_total = g_receta.num_ciclos * g_receta.repeticiones;
    }
}

void cmd_set_fase(JsonObjectConst obj) {
    uint8_t nueva = obj["fase"] | (uint8_t)(g_fase_actual + 1);
    g_fase_actual = nueva;
    if (g_state == MachineState::WAITING_OP) {
        g_state = MachineState::RUNNING;
        led_set_state(g_state);
    }
    mqtt_publish_status();
    DBGF("[CMD] Fase → %d\n", g_fase_actual);
}

void cmd_set_pid_sp(JsonObjectConst obj) {
#if HAS_PID
    g_temp_setpoint = obj["sp"] | TEMP_SP_DEFAULT;
    DBGF("[PID] Nuevo setpoint: %.1f°C\n", g_temp_setpoint);
#else
    (void)obj;
#endif
}

void cmd_nuevo_ciclo() {
    if (g_state == MachineState::WAITING_OP ||
        g_state == MachineState::IDLE) {
        g_state = MachineState::RUNNING;
        led_set_state(g_state);
        mqtt_publish_status();
        DBGLN("[CMD] Nuevo ciclo solicitado por operario");
    }
}

void cmd_llenado(JsonObjectConst obj) {
#if HAS_BOMBA_LLEN
    bool on = obj["on"] | false;
    on ? relay_on(PIN_BOMBA_LLENADO) : relay_off(PIN_BOMBA_LLENADO);
    DBGF("[CMD] Llenado manual: %s\n", on ? "ON" : "OFF");
#else
    (void)obj;
#endif
}

// =============================================================
//  MÁQUINA DE ESTADOS – run cada iteración del loop()
// =============================================================
void state_machine_run() {
    // Emergencia tiene máxima prioridad
    if (g_state == MachineState::EMERGENCY) return;

    // ── Botón emergencia físico (debounce 300 ms) ─────────────
    static uint32_t t_emerg_db = 0;
    if (digitalRead(PIN_BTN_EMERG) == LOW &&
        millis() - t_emerg_db > 300UL) {
        t_emerg_db = millis();
        if (!g_emergency) cmd_emergency();
        return;
    }

    // ── WAITING_OP: botón FASE confirma presencia operario ────
    static uint32_t t_fase_db = 0;
    if (g_state == MachineState::WAITING_OP &&
        digitalRead(PIN_BTN_FASE) == LOW &&
        millis() - t_fase_db > 300UL) {
        t_fase_db = millis();
        g_state = MachineState::RUNNING;
        led_set_state(g_state);
        DBGLN("[STATE] WAITING_OP → RUNNING (botón FASE)");
    }

    // ── Botón CICLO: solicitar nuevo ciclo (OP009) ────────────
    static uint32_t t_ciclo_db = 0;
    if (digitalRead(PIN_BTN_CICLO) == LOW &&
        millis() - t_ciclo_db > 300UL) {
        t_ciclo_db = millis();
        cmd_nuevo_ciclo();
    }

    // ── Llenado manual OP005 por botón físico ─────────────────
#if HAS_BOMBA_LLEN && defined(PIN_BTN_LLENADO) && PIN_BTN_LLENADO >= 0
    bool llen_btn = (digitalRead(PIN_BTN_LLENADO) == LOW);
    relay_is_on(PIN_BOMBA_LLENADO) != llen_btn &&
        (llen_btn ? relay_on(PIN_BOMBA_LLENADO) : relay_off(PIN_BOMBA_LLENADO));
#endif

    // ── Solo ejecutar ciclos si RUNNING ──────────────────────
    if (g_state != MachineState::RUNNING) return;

    // Despachar a la función de ciclo correcta
    if      (is_op003()) run_cycle_op003();
    else if (is_op005()) run_cycle_op005();
    else if (is_op006()) run_cycle_op006();
    else if (is_op009()) run_cycle_op009();
}

// =============================================================
//  CICLOS DE PROCESO
// =============================================================

// ─────────────────────────────────────────────────────────────
//  OP003 – Disolución Soportes NaOH
//  Secuencia válvulas 1→N, por cada válvula: N ciclos de la
//  receta (bombeo + aire + US). Repeticiones configurables.
// ─────────────────────────────────────────────────────────────
void run_cycle_op003() {
    if (g_receta.num_ciclos == 0 || g_receta.num_valvulas == 0) {
        DBGLN("[OP003] Receta vacía, no se ejecuta");
        g_state = MachineState::IDLE;
        led_set_state(g_state);
        return;
    }

    DBGF("[OP003] Inicio: rep=%d  val=%d  ciclos=%d\n",
         g_receta.repeticiones, g_receta.num_valvulas, g_receta.num_ciclos);

    g_ciclo_actual = 0;
    g_ciclo_total  = g_receta.repeticiones *
                     g_receta.num_valvulas  *
                     g_receta.num_ciclos;

    for (uint8_t rep = 0;
         rep < g_receta.repeticiones && !g_emergency;
         rep++) {

        for (uint8_t v = 1;
             v <= g_receta.num_valvulas && !g_emergency;
             v++) {

            // Activar solo la válvula activa
            set_all_valves(false);
            set_valve(v, true);
            DBGF("[OP003] Válvula %d activa\n", v);

            for (uint8_t ci = 0;
                 ci < g_receta.num_ciclos && !g_emergency;
                 ci++) {

                g_ciclo_actual++;
                CicloReceta& c = g_receta.ciclos[ci];
                lcd_show_cycle(g_ciclo_actual, g_ciclo_total, c.tipo);
                DBGF("[OP003] Ciclo %d/%d | bombeo=%ds/%d%% aire=%ds US=%ds\n",
                     g_ciclo_actual, g_ciclo_total,
                     c.t_bombeo_s, c.bomba_pct, c.t_aire_s, c.t_us_s);

                // Paso 1: Bombeo
                if (c.t_bombeo_s > 0 && c.bomba_pct > 0) {
                    set_bomba_pct(c.bomba_pct);
                    WAIT_MS((uint32_t)c.t_bombeo_s * 1000UL);
                    set_bomba_pct(0);
                }
                if (g_emergency) break;

                // Paso 2: Inyección de aire
                if (c.t_aire_s > 0) {
                    set_aire(true);
                    WAIT_MS((uint32_t)c.t_aire_s * 1000UL);
                    set_aire(false);
                }
                if (g_emergency) break;

                // Paso 3: Ultrasonidos
                if (c.t_us_s > 0) {
                    set_ultrasonidos(true);
                    WAIT_MS((uint32_t)c.t_us_s * 1000UL);
                    set_ultrasonidos(false);
                }

                mqtt_publish_telemetry();
                fs_save_state();
            } // fin ciclos
        } // fin válvulas
    } // fin repeticiones

    // Apagado seguro y fin
    set_all_valves(false);
    set_bomba_pct(0);
    set_aire(false);
    set_ultrasonidos(false);

    if (!g_emergency) {
        g_state = MachineState::IDLE;
        led_set_state(g_state);
        mqtt_publish_status();
        mqtt_publish_alarm("OP003_FIN", "Disolucion soportes completada", "INFO");
        DBGLN("[OP003] Ciclo completo");
    }
}

// ─────────────────────────────────────────────────────────────
//  OP005 – Aclarado (agua desionizada + ácido acético)
//  Para cada ciclo de receta: indicar al operario con luz,
//  esperar confirmación, ejecutar bombeo + aire + US.
// ─────────────────────────────────────────────────────────────
void run_cycle_op005() {
    if (g_receta.num_ciclos == 0) {
        DBGLN("[OP005] Receta vacía, abortando");
        g_state = MachineState::IDLE;
        led_set_state(g_state);
        return;
    }

    DBGF("[OP005] Inicio: %d ciclos\n", g_receta.num_ciclos);
    g_ciclo_total = g_receta.num_ciclos;

    for (uint8_t ci = 0;
         ci < g_receta.num_ciclos && !g_emergency;
         ci++) {

        g_ciclo_actual = ci + 1;
        CicloReceta& c = g_receta.ciclos[ci];
        DBGF("[OP005] Ciclo %d/%d tipo=%s\n",
             g_ciclo_actual, g_ciclo_total, c.tipo);

        // ── Señal visual al operario: conectar puerto correcto ──
#if HAS_LUZ_OP
        relay_on(PIN_LUZ_OPERARIO);
#endif
        lcd_show_cycle(g_ciclo_actual, g_ciclo_total, c.tipo);

        // Seleccionar válvula según tipo de ciclo
        if (strcmp(c.tipo, "AGUA") == 0) {
            set_valve(1, true);
            set_valve(2, false);
        } else { // ACIDO_ACETICO o cualquier otro
            set_valve(1, false);
            set_valve(2, true);
        }

        // ── Esperar confirmación del operario (máx 5 minutos) ──
        g_state = MachineState::WAITING_OP;
        led_set_state(g_state);
        uint32_t t_wait_op = millis();
        while (g_state == MachineState::WAITING_OP && !g_emergency) {
            if (millis() - t_wait_op > 300000UL) {
                // Timeout: publicar alarma pero continuar
                mqtt_publish_alarm("OP005_TIMEOUT",
                    "Timeout esperando confirmacion operario", "WARN");
                break;
            }
            // Botón físico FASE
            if (digitalRead(PIN_BTN_FASE) == LOW) {
                delay(50); // debounce
                if (digitalRead(PIN_BTN_FASE) == LOW) break;
            }
            mqtt_loop();
            led_update();
            keypad_handle();
            esp_task_wdt_reset();
            vTaskDelay(pdMS_TO_TICKS(10));
        }
        if (g_emergency) break;

#if HAS_LUZ_OP
        relay_off(PIN_LUZ_OPERARIO);
#endif
        g_state = MachineState::RUNNING;
        led_set_state(g_state);

        // ── Ejecutar ciclo ────────────────────────────────────
        // Bombeo
        if (c.t_bombeo_s > 0 && c.bomba_pct > 0) {
            set_bomba_pct(c.bomba_pct);
            WAIT_MS((uint32_t)c.t_bombeo_s * 1000UL);
            set_bomba_pct(0);
        }
        if (g_emergency) break;

        // Aire
        if (c.t_aire_s > 0) {
            set_aire(true);
            WAIT_MS((uint32_t)c.t_aire_s * 1000UL);
            set_aire(false);
        }
        if (g_emergency) break;

        // Ultrasonidos
        if (c.t_us_s > 0) {
            set_ultrasonidos(true);
            WAIT_MS((uint32_t)c.t_us_s * 1000UL);
            set_ultrasonidos(false);
        }

        mqtt_publish_telemetry();
    } // fin for ciclos

    // Apagado seguro
    set_all_valves(false);
    set_bomba_pct(0);
    set_aire(false);
    set_ultrasonidos(false);
#if HAS_LUZ_OP
    relay_off(PIN_LUZ_OPERARIO);
#endif

    if (!g_emergency) {
        g_state = MachineState::IDLE;
        led_set_state(g_state);
        mqtt_publish_status();
        mqtt_publish_alarm("OP005_FIN", "Aclarado completado", "INFO");
        DBGLN("[OP005] Aclarado completo");
    }
}

// ─────────────────────────────────────────────────────────────
//  OP006 / OP010 – Secado molde / Extracción acetona
//  Ciclos: PURGA → CALENTAMIENTO (PID) → VACÍO
//  Mismo hardware, receta diferente según g_op_activa.
// ─────────────────────────────────────────────────────────────
void run_cycle_op006() {
    if (g_receta.num_ciclos == 0) {
        DBGLN("[OP006] Receta vacía, abortando");
        g_state = MachineState::IDLE;
        led_set_state(g_state);
        return;
    }

    DBGF("[OP006/%s] Inicio: rep=%d  ciclos_por_rep=%d\n",
         g_op_activa, g_receta.repeticiones, g_receta.num_ciclos);

    g_ciclo_actual = 0;
    g_ciclo_total  = g_receta.repeticiones * g_receta.num_ciclos;

    for (uint8_t rep = 0;
         rep < g_receta.repeticiones && !g_emergency;
         rep++) {

        DBGF("[OP006] Repetición %d/%d\n", rep+1, g_receta.repeticiones);

        for (uint8_t ci = 0;
             ci < g_receta.num_ciclos && !g_emergency;
             ci++) {

            g_ciclo_actual++;
            CicloReceta& c = g_receta.ciclos[ci];
            lcd_show_cycle(g_ciclo_actual, g_ciclo_total, c.tipo);
            DBGF("[OP006] Ciclo %d/%d  fase=%s\n",
                 g_ciclo_actual, g_ciclo_total, c.tipo);

            // ── FASE PURGA ────────────────────────────────────
            if (strcmp(c.tipo, "PURGA") == 0) {
                DBGF("[PURGA] %d pulsos de %d ms\n", c.n_pulsos, c.t_purga_ms);
                for (uint8_t p = 0;
                     p < c.n_pulsos && !g_emergency;
                     p++) {
                    relay_on(PIN_VALV_PURGA);
                    WAIT_MS(c.t_purga_ms);
                    relay_off(PIN_VALV_PURGA);
                    WAIT_MS(200);
                    DBGF("[PURGA] Pulso %d/%d\n", p+1, c.n_pulsos);
                }
            }

            // ── FASE CALENTAMIENTO (PID) ──────────────────────
            else if (strcmp(c.tipo, "CALENTAMIENTO") == 0) {
                g_temp_setpoint = c.temp_sp;
#if HAS_PID
                pid.SetMode(QuickPID::Control::automatic);
#endif
                relay_on(PIN_VALV_CALOR);
                DBGF("[CALOR] SP=%.1f°C  t=%ds\n", c.temp_sp, c.t_calor_s);

                uint32_t t_calor_start = millis();
                uint32_t t_calor_ms    = (uint32_t)c.t_calor_s * 1000UL;

                while (millis() - t_calor_start < t_calor_ms && !g_emergency) {
                    // Leer temperatura y calcular PID
                    g_temp_actual = read_temperature();
#if HAS_PID
                    pid.Compute();
                    set_calefactor(g_pid_output > 50.0f);
#else
                    // Sin PID: bang-bang simple ±2°C
                    set_calefactor(g_temp_actual < (g_temp_setpoint - 1.0f));
#endif
#if defined(PIN_LED_TEMP_OK) && PIN_LED_TEMP_OK >= 0
                    bool at_sp = (g_temp_actual >= g_temp_setpoint - 2.0f);
                    digitalWrite(PIN_LED_TEMP_OK, at_sp ? HIGH : LOW);
#endif
                    lcd_show_temp(g_temp_actual, g_temp_setpoint);

                    uint32_t elapsed = millis() - t_calor_start;
                    DBGF("[CALOR] T=%.1f/%.1f°C  PID=%.1f%%  t=%lus/%ds\n",
                         g_temp_actual, g_temp_setpoint,
                         g_pid_output, elapsed/1000UL, c.t_calor_s);

                    mqtt_publish_telemetry();
                    WAIT_MS(PID_SAMPLE_MS);
                }

                relay_off(PIN_VALV_CALOR);
                set_calefactor(false);
#if HAS_PID
                pid.SetMode(QuickPID::Control::manual);
                g_pid_output = 0.0f;
#endif
#if defined(PIN_LED_TEMP_OK) && PIN_LED_TEMP_OK >= 0
                digitalWrite(PIN_LED_TEMP_OK, LOW);
#endif
            }

            // ── FASE VACÍO (Venturi) ──────────────────────────
            else if (strcmp(c.tipo, "VACIO") == 0) {
                DBGF("[VACIO] Venturi=%ds  hold=%ds\n",
                     c.t_venturi_s, c.t_vacio_s);

                // Activar Venturi durante t_venturi_s (genera vacío)
                relay_on(PIN_VENTURI);
#if defined(PIN_VALV_CAMPANA) && PIN_VALV_CAMPANA >= 0
                relay_on(PIN_VALV_CAMPANA);
#endif
                WAIT_MS((uint32_t)c.t_venturi_s * 1000UL);

                // Venturi off, mantener vacío t_vacio_s
                relay_off(PIN_VENTURI);
                WAIT_MS((uint32_t)c.t_vacio_s * 1000UL);

                // Aliviar presión
#if defined(PIN_VALV_CAMPANA) && PIN_VALV_CAMPANA >= 0
                relay_off(PIN_VALV_CAMPANA);
#endif
                DBGLN("[VACIO] Ciclo de vacío completado");
            }

            else {
                DBGF("[OP006] Tipo de fase desconocido: '%s'\n", c.tipo);
            }

            mqtt_publish_telemetry();
        } // fin ciclos por repetición
    } // fin repeticiones

    // Apagado seguro
    safe_shutdown();

    if (!g_emergency) {
        g_state = MachineState::IDLE;
        led_set_state(g_state);
        mqtt_publish_status();
        char msg[64];
        snprintf(msg, sizeof(msg), "%s completado", g_op_activa);
        mqtt_publish_alarm("OP006_FIN", msg, "INFO");
        DBGF("[OP006/%s] Proceso completado\n", g_op_activa);
    }
}

// ─────────────────────────────────────────────────────────────
//  OP009 – Disolución Molde (Acetona)
//  3 fases manuales. Cada ciclo dura t_ciclo_h horas.
//  Al finalizar cada ciclo el operario decide si repetir.
// ─────────────────────────────────────────────────────────────
void run_cycle_op009() {
    uint32_t t_ciclo_ms = (uint32_t)(g_receta.t_ciclo_h * 3600.0f * 1000.0f);

    g_ciclo_actual++;
    DBGF("[OP009] Fase=%d  Ciclo=%d  duración=%.1fh\n",
         g_fase_actual, g_ciclo_actual, g_receta.t_ciclo_h);

    // Seleccionar parámetros según la fase
    bool use_us   = true;
    bool use_pump = true;
    uint8_t pump_pct = 60;
    const char* fase_desc = "Disolucion";

    if (g_fase_actual <= 2) {
        // Fases 1 y 2: ultrasonidos + bomba
        uint8_t ci = (uint8_t)std::min((int)g_fase_actual - 1,
                                       (int)g_receta.num_ciclos - 1);
        if (g_receta.num_ciclos > 0) {
            CicloReceta& c = g_receta.ciclos[ci];
            use_us    = c.us_on;
            use_pump  = c.bomba_on;
            pump_pct  = c.bomba_pct > 0 ? c.bomba_pct : 60;
            fase_desc = (g_fase_actual == 1) ? "Dis. externa ABS"
                                             : "Dis. interna ABS";
        }
    } else {
        // Fase 3: destilado – sin US, sin bomba
        use_us    = false;
        use_pump  = false;
        fase_desc = "Destilado";
    }

    DBGF("[OP009] US=%d  Bomba=%d/%d%%\n", use_us, use_pump, pump_pct);

    // Activar actuadores de la fase
    set_ultrasonidos(use_us);
    set_bomba_pct(use_pump ? pump_pct : 0);

    // Activar válvulas
    if (PIN_VALV_ENTRADA >= 0) relay_on(PIN_VALV_ENTRADA);
    if (g_fase_actual == 3 && PIN_VALV_SALIDA >= 0) {
        relay_on(PIN_VALV_SALIDA); // destilado: abrir salida a tanque externo
    }

    lcd_show_cycle(g_ciclo_actual, 0, fase_desc);

    // ── Temporizador del ciclo (no bloqueante) ────────────────
    uint32_t t_start  = millis();
    uint32_t t_lcd_op = millis();

    while (millis() - t_start < t_ciclo_ms && !g_emergency) {
        uint32_t elapsed   = millis() - t_start;
        uint32_t remaining = t_ciclo_ms - elapsed;

        // Actualizar LCD cada 30s para no saturar I2C
        if (millis() - t_lcd_op >= 30000UL) {
            t_lcd_op = millis();
            lcd.setCursor(0, 2);
            lcd.printf("Fase%d Rest:%02luh%02lum  ",
                       g_fase_actual,
                       remaining / 3600000UL,
                       (remaining % 3600000UL) / 60000UL);
            lcd.setCursor(0, 3);
            g_temp_actual = read_temperature();
            lcd.printf("T.Acetona: %5.1f C ", g_temp_actual);
        }

        mqtt_publish_telemetry();
        WAIT_MS(30000UL);  // espera 30s y re-evalúa
    }

    // ── Fin del ciclo: apagar actuadores ─────────────────────
    set_ultrasonidos(false);
    set_bomba_pct(0);
    if (PIN_VALV_ENTRADA >= 0) relay_off(PIN_VALV_ENTRADA);
    if (PIN_VALV_SALIDA  >= 0) relay_off(PIN_VALV_SALIDA);

    if (!g_emergency) {
        // Pasar a WAITING_OP para que el operario decida
        g_state = MachineState::WAITING_OP;
        led_set_state(g_state);
        mqtt_publish_status();
        mqtt_publish_alarm("OP009_CICLO_FIN",
            "Ciclo OP009 completado. Inspeccionar pieza.", "WARN");

        lcd.setCursor(0, 0); lcd.print("Ciclo completado    ");
        lcd.setCursor(0, 1); lcd.print("# Nuevo ciclo       ");
        lcd.setCursor(0, 2); lcd.print("B Stop / D Fase     ");
        lcd.setCursor(0, 3); lcd.printf("Ciclo %2d  Fase %d   ",
                                        g_ciclo_actual, g_fase_actual);
        DBGLN("[OP009] Fin de ciclo. Esperando decisión operario.");
        // El operario pulsará BTN_CICLO / 'D' en teclado / MQTT nuevo_ciclo
        // para volver a RUNNING, o BTN_EMERG / 'B' para STOP
    }
}

// =============================================================
//  ACTUADORES
// =============================================================

void set_valve(uint8_t n, bool on) {
    switch (n) {
        case 1: on ? relay_on(PIN_VALV_1) : relay_off(PIN_VALV_1); break;
        case 2: on ? relay_on(PIN_VALV_2) : relay_off(PIN_VALV_2); break;
        case 3: on ? relay_on(PIN_VALV_3) : relay_off(PIN_VALV_3); break;
        case 4: on ? relay_on(PIN_VALV_4) : relay_off(PIN_VALV_4); break;
        default: DBGF("[VALV] Número inválido: %d\n", n); break;
    }
}

void set_all_valves(bool on) {
    set_valve(1, on); set_valve(2, on);
    set_valve(3, on); set_valve(4, on);
}

void set_bomba_pct(uint8_t pct) {
#if HAS_BOMBA_PWM
    if (pct > 100) pct = 100;
    uint8_t duty = (uint8_t)((uint32_t)pct * 255UL / 100UL);
    ledcWrite(PWM_CHANNEL, duty);
#else
    (void)pct;
#endif
}

void set_aire(bool on) {
#if HAS_AIRE
    on ? relay_on(PIN_AIRE) : relay_off(PIN_AIRE);
#else
    (void)on;
#endif
}

void set_ultrasonidos(bool on) {
#if HAS_ULTRASONIDOS
    on ? relay_on(PIN_ULTRASONIDOS) : relay_off(PIN_ULTRASONIDOS);
#else
    (void)on;
#endif
}

void set_venturi(bool on) {
#if HAS_VENTURI
    on ? relay_on(PIN_VENTURI) : relay_off(PIN_VENTURI);
#else
    (void)on;
#endif
}

void set_calefactor(bool on) {
#if HAS_CALEFACTOR
    on ? relay_on(PIN_CALEFACTOR) : relay_off(PIN_CALEFACTOR);
#else
    (void)on;
#endif
}

// Apagado de emergencia: TODOS los actuadores OFF
void safe_shutdown() {
    set_all_valves(false);
    set_bomba_pct(0);
    set_aire(false);
    set_ultrasonidos(false);
    set_venturi(false);
    set_calefactor(false);
    relay_off(PIN_VALV_CALOR);
    relay_off(PIN_VALV_PURGA);
    relay_off(PIN_VALV_CAMPANA);
    relay_off(PIN_LUZ_OPERARIO);
    relay_off(PIN_BOMBA_LLENADO);
#if HAS_PID
    pid.SetMode(QuickPID::Control::manual);
    g_pid_output = 0.0f;
#endif
    DBGLN("[SAFE] *** Todos los actuadores APAGADOS ***");
}

// =============================================================
//  SENSORES
// =============================================================
float read_temperature() {
#if HAS_TEMP
  #if defined(USE_DS18B20) && USE_DS18B20
    ds18b20.requestTemperatures();
    float t = ds18b20.getTempCByIndex(0);
    if (t == DEVICE_DISCONNECTED_C || t < -55.0f || t > 150.0f) {
        mqtt_publish_alarm("TEMP_SENSOR_ERR",
            "DS18B20 desconectado o fuera de rango", "WARN");
        return g_temp_actual; // devolver último valor válido
    }
    return t;
  #else
    // NTC 10 kΩ B=3950, divisor con 10 kΩ, referencia 3.3 V
    int   raw = analogRead(PIN_TEMP_SENSOR);
    float v   = raw * 3.3f / 4095.0f;
    float r   = 10000.0f * v / (3.3f - v + 0.001f);
    float t   = 1.0f / (logf(r / 10000.0f) / 3950.0f + 1.0f / 298.15f) - 273.15f;
    return t;
  #endif
#else
    return 0.0f;
#endif
}

// =============================================================
//  LEDs
// =============================================================
void led_set_state(MachineState s) {
    // Apagar todos
    if (PIN_LED_ESPERA >= 0) digitalWrite(PIN_LED_ESPERA, LOW);
    if (PIN_LED_ACTIVO >= 0) digitalWrite(PIN_LED_ACTIVO, LOW);
    if (PIN_LED_ERROR  >= 0) digitalWrite(PIN_LED_ERROR,  LOW);

    switch (s) {
        case MachineState::IDLE:
            break; // todos apagados
        case MachineState::WAITING_OP:
            // Parpadeo gestionado en led_update()
            break;
        case MachineState::RUNNING:
            if (PIN_LED_ACTIVO >= 0) digitalWrite(PIN_LED_ACTIVO, HIGH);
            break;
        case MachineState::PAUSED:
            // Parpadeo lento verde
            break;
        case MachineState::ALARM:
            if (PIN_LED_ERROR  >= 0) digitalWrite(PIN_LED_ERROR,  HIGH);
            break;
        case MachineState::EMERGENCY:
            if (PIN_LED_ERROR  >= 0) digitalWrite(PIN_LED_ERROR,  HIGH);
            if (PIN_LED_ACTIVO >= 0) digitalWrite(PIN_LED_ACTIVO, LOW);
            if (PIN_LED_ESPERA >= 0) digitalWrite(PIN_LED_ESPERA, LOW);
            break;
    }
    // Reset parpadeo
    led_blink_st = false;
    t_led_blink  = millis();
}

void led_update() {
    uint32_t now = millis();

    // WAITING_OP → parpadeo 1 Hz LED amarillo
    if (g_state == MachineState::WAITING_OP) {
        if (now - t_led_blink >= 500UL) {
            t_led_blink  = now;
            led_blink_st = !led_blink_st;
            if (PIN_LED_ESPERA >= 0)
                digitalWrite(PIN_LED_ESPERA, led_blink_st ? HIGH : LOW);
        }
    }

    // EMERGENCY → parpadeo rápido 5 Hz LED rojo
    if (g_state == MachineState::EMERGENCY) {
        if (now - t_led_blink >= 100UL) {
            t_led_blink  = now;
            led_blink_st = !led_blink_st;
            if (PIN_LED_ERROR >= 0)
                digitalWrite(PIN_LED_ERROR, led_blink_st ? HIGH : LOW);
        }
    }

    // LED onboard parpadea cada 2s (heartbeat visual)
    if (now - t_builtin_led >= 2000UL) {
        t_builtin_led = now;
        digitalWrite(PIN_BUILTIN_LED, !digitalRead(PIN_BUILTIN_LED));
    }
}

// =============================================================
//  LCD
// =============================================================
void lcd_init() {
    lcd.init();
    lcd.backlight();
    lcd.clear();
    DBGLN("[LCD] Inicializado 20x4");
}

void lcd_show_status() {
    lcd.setCursor(0, 0);
    lcd.printf("%-12s %s", MACHINE_ID, g_sn[0] ? g_sn : "---     ");
    lcd.setCursor(0, 1);
    lcd.printf("Estado: %-12s", state_str(g_state));
    lcd.setCursor(0, 2);
    lcd.printf("Receta: %-12s", g_receta.receta_id);
    lcd.setCursor(0, 3);
    lcd.printf("Ciclo: %3d/%3d  F:%d ",
               g_ciclo_actual, g_ciclo_total, g_fase_actual);
}

void lcd_show_cycle(uint8_t cur, uint8_t tot, const char* tipo) {
    lcd.setCursor(0, 2);
    if (tot > 0)
        lcd.printf("C:%2d/%2d %-11s", cur, tot, tipo ? tipo : "");
    else
        lcd.printf("Ciclo %-14s", tipo ? tipo : "");
}

void lcd_show_temp(float actual, float sp) {
    lcd.setCursor(0, 3);
    lcd.printf("T:%5.1f/%5.1f C    ", actual, sp);
}

void lcd_show_alarm(const char* msg) {
    lcd.setCursor(0, 3);
    lcd.printf("!%-19s", msg ? msg : "ERROR");
}

void lcd_clear_row(uint8_t row) {
    lcd.setCursor(0, row);
    lcd.print("                    "); // 20 espacios
}

// =============================================================
//  TECLADO
// =============================================================
void keypad_handle() {
    char key = keypad.getKey();
    if (!key) return;

    DBGF("[KP] Tecla: '%c'\n", key);

    // Dígitos → buffer SN
    if (key >= '0' && key <= '9') {
        if (g_kp_buf.length() < 20) {
            g_kp_buf += key;
            lcd.setCursor(0, 1);
            lcd.printf("SN:%-17s", g_kp_buf.c_str());
        }
        return;
    }

    switch (key) {
        case '#': // Confirmar SN
            if (g_kp_buf.length() > 0) {
                strlcpy(g_sn, g_kp_buf.c_str(), sizeof(g_sn));
                g_kp_buf   = "";
                g_sn_ready = true;
                lcd.setCursor(0, 1);
                lcd.printf("SN:%-17s", g_sn);
                DBGF("[KP] SN confirmado: '%s'\n", g_sn);
            }
            break;

        case '*': // Borrar buffer
            g_kp_buf = "";
            lcd.setCursor(0, 1);
            lcd.print("SN:---              ");
            break;

        case 'A': // START manual (si hay SN y máquina idle)
            if (g_sn[0] != '\0' && g_state == MachineState::IDLE) {
                JsonDocument doc;
                doc["sn"] = g_sn;
                doc["op"] = MACHINE_ID;
                cmd_start(doc.as<JsonObjectConst>());
            } else if (g_sn[0] == '\0') {
                lcd_show_alarm("Introduce SN primero");
            }
            break;

        case 'B': // STOP
            cmd_stop();
            break;

        case 'C': // Repetir ciclo (OP009)
            cmd_nuevo_ciclo();
            break;

        case 'D': // Confirmar fase / operario presente
            if (g_state == MachineState::WAITING_OP) {
                g_state = MachineState::RUNNING;
                led_set_state(g_state);
                DBGLN("[KP] 'D' → RUNNING");
            }
            break;
    }
}

// =============================================================
//  UTILIDADES
// =============================================================
String get_chip_id() {
    uint64_t mac = ESP.getEfuseMac();
    char buf[13];
    snprintf(buf, sizeof(buf), "%04X%08X",
             (uint16_t)(mac >> 32),
             (uint32_t)(mac & 0xFFFFFFFFULL));
    return String(buf);
}

String build_client_id() {
    return String(MACHINE_ID) + "_" + get_chip_id();
}
