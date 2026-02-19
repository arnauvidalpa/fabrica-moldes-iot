/*
 * sketch.ino  –  OP009 Disolución Molde Acetona
 * Sketch AUTÓNOMO para Wokwi.
 *
 * Pines (pins.h v1.2 – OP009):
 *   PIN_ULTRASONIDOS=26  PIN_BOMBA_PWM=25
 *   PIN_VALV_ENTRADA=27  PIN_VALV_SALIDA=14
 *   PIN_TEMP_SENSOR=32   (DS18B20 OneWire)
 *   PIN_BTN_FASE=18  PIN_BTN_EMERG=19  PIN_BTN_CICLO=5
 *   PIN_LED_ESPERA=21  PIN_LED_ACTIVO=22  PIN_LED_ERROR=23
 *   PIN_SDA=4  PIN_SCL=15
 *   KP_ROW:{13,16,17,34}  KP_COL:{35,36,39,0}
 */

#include <Arduino.h>
#include <WiFi.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <Keypad.h>
#include <OneWire.h>
#include <DallasTemperature.h>

#define MACHINE_ID    "OP009"
#define WIFI_SSID     "Wokwi-GUEST"
#define WIFI_PASS     ""
#define MQTT_BROKER   "192.168.1.100"   // ← IP de tu PC con Mosquitto
#define MQTT_PORT     1883
#define MQTT_USER     "fabrica"
#define MQTT_PASS     "fab2026"

// Pines (pins.h v1.2)
#define PIN_ULTRASONIDOS 26
#define PIN_BOMBA_PWM    25
#define PIN_VALV_ENTRADA 27
#define PIN_VALV_SALIDA  14
#define PIN_TEMP_SENSOR  32
#define PIN_BTN_FASE     18
#define PIN_BTN_EMERG    19
#define PIN_BTN_CICLO     5
#define PIN_LED_ESPERA   21
#define PIN_LED_ACTIVO   22
#define PIN_LED_ERROR    23
#define PIN_SDA           4
#define PIN_SCL          15
#define PIN_BUILTIN_LED   2

// Teclado 4×4
const byte KP_ROWS=4, KP_COLS=4;
char keymap[KP_ROWS][KP_COLS] = {
  {'1','2','3','A'}, {'4','5','6','B'},
  {'7','8','9','C'}, {'*','0','#','D'}
};
byte rowPins[KP_ROWS] = {13, 16, 17, 34};
byte colPins[KP_COLS] = {35, 36, 39,  0};
Keypad keypad(makeKeymap(keymap), rowPins, colPins, KP_ROWS, KP_COLS);

// DS18B20 (temperatura acetona)
OneWire           ow(PIN_TEMP_SENSOR);
DallasTemperature ds18b20(&ow);

// Topics MQTT
#define _BASE        "fabrica/maquinas/" MACHINE_ID
#define T_TELEMETRY  _BASE "/telemetry"
#define T_STATUS     _BASE "/status"
#define T_HEARTBEAT  _BASE "/heartbeat"
#define T_ALARM      _BASE "/alarm"
#define T_CMD_ALL    _BASE "/cmd/#"
#define T_SYS_ALARMS "fabrica/sistema/alertas"

WiFiClient        wifiClient;
PubSubClient      mqtt(wifiClient);
LiquidCrystal_I2C lcd(0x27, 20, 4);

// Estado global
enum class State { IDLE, WAITING_OP, RUNNING, ALARM, EMERGENCY };
State   g_state      = State::IDLE;
bool    g_emergency  = false;
char    g_sn[32]     = "";
uint8_t g_ciclo      = 0;
uint8_t g_fase       = 1;       // 1=externa, 2=interna, 3=destilado
uint8_t g_num_ciclos = 3;       // fases totales
float   g_temp       = 22.0f;  // temperatura acetona
bool    g_us_on      = false;
bool    g_vin_on     = false;
bool    g_vout_on    = false;
uint8_t g_bomba_pct  = 0;
String  g_kp_buf     = "";

// Timers
uint32_t t_hb=0, t_tel=0, t_lcd=0, t_blink=0, t_mqtt=0, t_temp=0;
bool     blink_st = false;

// Helpers
void relay_on (int p) { if(p>=0) digitalWrite(p, LOW);  }
void relay_off(int p) { if(p>=0) digitalWrite(p, HIGH); }

const char* state_str(State s) {
  switch(s) {
    case State::IDLE:       return "IDLE";
    case State::WAITING_OP: return "WAITING_OP";
    case State::RUNNING:    return "RUNNING";
    case State::ALARM:      return "ALARM";
    case State::EMERGENCY:  return "EMERGENCY";
    default:                return "UNKNOWN";
  }
}

void all_off() {
  relay_off(PIN_ULTRASONIDOS); g_us_on = false;
  relay_off(PIN_VALV_ENTRADA); g_vin_on = false;
  relay_off(PIN_VALV_SALIDA);  g_vout_on = false;
  ledcWrite(0, 0);             g_bomba_pct = 0;
}

void set_bomba(uint8_t pct) {
  g_bomba_pct = pct > 100 ? 100 : pct;
  ledcWrite(0, (uint32_t)g_bomba_pct * 255 / 100);
}

// Actualizar LCD
void lcd_update() {
  lcd.setCursor(0,0); lcd.printf("%-12s%-8s", MACHINE_ID, g_sn[0] ? g_sn : "---     ");
  lcd.setCursor(0,1); lcd.printf("Estado: %-12s", state_str(g_state));
  lcd.setCursor(0,2); lcd.printf("Ciclo:%d Fase:%d T:%4.1fC ", g_ciclo, g_fase, g_temp);
  lcd.setCursor(0,3); lcd.printf("US:%d Bom:%3d%% V:%d%d",
    g_us_on, g_bomba_pct, g_vin_on, g_vout_on);
}

// Actualizar LEDs de estado
void leds_update() {
  digitalWrite(PIN_LED_ESPERA, g_state==State::WAITING_OP && blink_st ? HIGH : LOW);
  digitalWrite(PIN_LED_ACTIVO, g_state==State::RUNNING    ? HIGH : LOW);
  bool err = (g_state==State::EMERGENCY || g_state==State::ALARM);
  digitalWrite(PIN_LED_ERROR, err && blink_st ? HIGH : LOW);
}

// Publicaciones MQTT
void pub_heartbeat() {
  char buf[256];
  snprintf(buf, sizeof(buf),
    "{\"ts\":%lu,\"uptime_s\":%lu,\"ip\":\"%s\","
    "\"rssi\":%d,\"state\":\"%s\",\"sn\":\"%s\","
    "\"heap\":%lu,\"machine\":\"" MACHINE_ID "\"}",
    millis(), millis()/1000UL,
    WiFi.localIP().toString().c_str(),
    WiFi.RSSI(), state_str(g_state), g_sn,
    (unsigned long)ESP.getFreeHeap());
  mqtt.publish(T_HEARTBEAT, buf, false);
}

void pub_telemetry() {
  char buf[512];
  snprintf(buf, sizeof(buf),
    "{\"machine\":\"" MACHINE_ID "\",\"sn\":\"%s\",\"ts\":%lu,"
    "\"estado\":\"%s\",\"ciclo_actual\":%d,\"fase\":%d,"
    "\"temp_acetona\":%.1f,\"us_on\":%s,\"bomba_pct\":%d,"
    "\"valv_entrada_on\":%s,\"valv_salida_on\":%s}",
    g_sn, millis(), state_str(g_state),
    g_ciclo, g_fase, g_temp,
    g_us_on  ? "true" : "false",
    g_bomba_pct,
    g_vin_on  ? "true" : "false",
    g_vout_on ? "true" : "false");
  mqtt.publish(T_TELEMETRY, buf, false);
}

void pub_alarm(const char* code, const char* msg_, const char* nivel="CRIT") {
  char buf[256];
  snprintf(buf, sizeof(buf),
    "{\"origen\":\"" MACHINE_ID "\",\"nivel\":\"%s\","
    "\"code\":\"%s\",\"msg\":\"%s\",\"ts\":%lu,\"sn\":\"%s\"}",
    nivel, code, msg_, millis(), g_sn);
  mqtt.publish(T_ALARM, buf, false);
  mqtt.publish(T_SYS_ALARMS, buf, false);
}

void pub_status() {
  char buf[256];
  snprintf(buf, sizeof(buf),
    "{\"machine\":\"" MACHINE_ID "\",\"estado\":\"%s\","
    "\"sn\":\"%s\",\"ciclo_actual\":%d,\"fase\":%d,"
    "\"temp_acetona\":%.1f}",
    state_str(g_state), g_sn, g_ciclo, g_fase, g_temp);
  mqtt.publish(T_STATUS, buf, true);
}

// Demo: configurar actuadores según fase
void set_fase(uint8_t fase) {
  g_fase = fase;
  all_off();
  switch(fase) {
    case 1:  // Disolución externa: US + bomba 60%
      relay_on(PIN_ULTRASONIDOS); g_us_on = true;
      relay_on(PIN_VALV_ENTRADA); g_vin_on = true;
      set_bomba(60);
      Serial.println("[OP009] Fase 1: Disolución externa");
      break;
    case 2:  // Disolución interna: US + bomba 70%
      relay_on(PIN_ULTRASONIDOS); g_us_on = true;
      relay_on(PIN_VALV_ENTRADA); g_vin_on = true;
      set_bomba(70);
      Serial.println("[OP009] Fase 2: Disolución interna");
      break;
    case 3:  // Destilado: solo válvula salida, sin US ni bomba
      relay_on(PIN_VALV_SALIDA); g_vout_on = true;
      Serial.println("[OP009] Fase 3: Destilado");
      break;
    default:
      Serial.printf("[OP009] Fase %d desconocida\n", fase);
  }
  pub_status();
  pub_telemetry();
}

// Callback MQTT
void mqtt_cb(char* topic, byte* payload, unsigned int length) {
  char buf[512];
  uint16_t len = length < 511 ? length : 511;
  memcpy(buf, payload, len); buf[len] = '\0';
  Serial.printf("[MQTT↓] %s | %s\n", topic, buf);

  JsonDocument doc;
  bool jok = (deserializeJson(doc, buf) == DeserializationError::Ok);

  if (strstr(topic, "/cmd/stop")) {
    all_off(); g_state = State::IDLE;
    pub_status(); return;
  }
  if (strstr(topic, "/cmd/emergency")) {
    g_emergency = true; all_off(); g_state = State::EMERGENCY;
    pub_alarm("EMERGENCY", "Parada de emergencia");
    pub_status(); return;
  }
  if (strstr(topic, "/cmd/start") && jok) {
    strncpy(g_sn, doc["sn"] | "SN_WOKWI", sizeof(g_sn));
    uint8_t fase_ini = doc["fase"] | 1;
    g_ciclo = 1;
    g_state = State::RUNNING;
    set_fase(fase_ini);
    return;
  }
  if (strstr(topic, "/cmd/nuevo_ciclo")) {
    if (g_state == State::WAITING_OP || g_state == State::RUNNING) {
      g_ciclo++;
      g_fase = 1;
      g_state = State::RUNNING;
      set_fase(1);
      Serial.printf("[OP009] Nuevo ciclo %d\n", g_ciclo);
    }
    return;
  }
  if (strstr(topic, "/cmd/fase") && jok) {
    uint8_t nueva = doc["fase"] | (g_fase + 1);
    if (nueva > 3) {
      // Ciclo completado: esperar operador
      all_off();
      g_state = State::WAITING_OP;
      pub_alarm("OP009_CICLO_FIN", "Ciclo completado, esperando operador", "INFO");
      pub_status();
    } else {
      g_state = State::RUNNING;
      set_fase(nueva);
    }
    return;
  }
}

void mqtt_reconnect() {
  if (WiFi.status() != WL_CONNECTED || mqtt.connected()) return;
  uint32_t now = millis();
  if (now - t_mqtt < 5000) return;
  t_mqtt = now;
  String cid = String(MACHINE_ID) + "_" + String((uint32_t)ESP.getEfuseMac(), HEX);
  Serial.printf("[MQTT] Conectando a %s...\n", MQTT_BROKER);
  if (mqtt.connect(cid.c_str(), MQTT_USER, MQTT_PASS,
                   T_ALARM, 1, false,
                   "{\"code\":\"LWT\",\"msg\":\"offline\"}")) {
    Serial.println("[MQTT] Conectado ✓");
    mqtt.subscribe(T_CMD_ALL, 1);
    pub_heartbeat();
    pub_status();
  } else {
    Serial.printf("[MQTT] Fallo rc=%d\n", mqtt.state());
  }
}

void setup() {
  Serial.begin(115200);
  Serial.println("\n=== " MACHINE_ID " – Wokwi Simulator ===");
  Serial.println("    Disolución Molde Acetona – 3 fases");

  // Relés (activo LOW)
  int relays[] = {PIN_ULTRASONIDOS, PIN_VALV_ENTRADA, PIN_VALV_SALIDA};
  for (int p : relays) { pinMode(p, OUTPUT); digitalWrite(p, HIGH); }

  // LEDs de estado
  int leds[] = {PIN_LED_ESPERA, PIN_LED_ACTIVO, PIN_LED_ERROR, PIN_BUILTIN_LED};
  for (int p : leds) { pinMode(p, OUTPUT); digitalWrite(p, LOW); }

  // Botones con pull-up
  int btns[] = {PIN_BTN_FASE, PIN_BTN_EMERG, PIN_BTN_CICLO};
  for (int p : btns) pinMode(p, INPUT_PULLUP);

  // PWM bomba → canal LEDC 0, 5kHz, 8 bits
  ledcSetup(0, 5000, 8);
  ledcAttachPin(PIN_BOMBA_PWM, 0);
  ledcWrite(0, 0);

  // DS18B20
  ds18b20.begin();
  Serial.printf("[TEMP] DS18B20 sensores: %d\n", ds18b20.getDeviceCount());

  // I2C + LCD
  Wire.begin(PIN_SDA, PIN_SCL);
  lcd.init(); lcd.backlight(); lcd.clear();
  lcd.setCursor(0,0); lcd.print(MACHINE_ID " – Wokwi     ");
  lcd.setCursor(0,1); lcd.print("Conectando WiFi...  ");

  // WiFi (red Wokwi-GUEST, sin contraseña)
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  Serial.print("[WiFi] Conectando");
  uint32_t t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis()-t0 < 15000) {
    delay(500); Serial.print(".");
  }
  if (WiFi.status() == WL_CONNECTED) {
    Serial.printf("\n[WiFi] IP: %s\n", WiFi.localIP().toString().c_str());
    lcd.setCursor(0,1);
    lcd.printf("IP:%-17s", WiFi.localIP().toString().c_str());
  } else {
    Serial.println("\n[WiFi] Sin conexion – modo offline");
    lcd.setCursor(0,1); lcd.print("WiFi: SIN CONEXION  ");
  }

  // MQTT
  mqtt.setServer(MQTT_BROKER, MQTT_PORT);
  mqtt.setCallback(mqtt_cb);
  mqtt.setBufferSize(2048);
  mqtt.setKeepAlive(60);

  lcd.setCursor(0,2); lcd.print("Listo.              ");
  lcd.setCursor(0,3); lcd.print("Tecla A=inicio      ");
  Serial.println("[SETUP] Listo. Pulsa 'A' en teclado o env. cmd/start\n");
}

void loop() {
  mqtt_reconnect();
  if (mqtt.connected()) mqtt.loop();
  uint32_t now = millis();

  // Botón EMERGENCY (prioridad máxima)
  if (digitalRead(PIN_BTN_EMERG) == LOW && !g_emergency) {
    g_emergency = true; all_off(); g_state = State::EMERGENCY;
    pub_alarm("BTN_EMERG", "Boton emergencia fisico");
    pub_status();
    Serial.println("[BTN] EMERGENCY físico");
    delay(300);
  }

  // Botón FASE → avanzar a la siguiente fase
  static uint32_t t_fase_db = 0;
  if (digitalRead(PIN_BTN_FASE) == LOW && now-t_fase_db > 300 && !g_emergency) {
    t_fase_db = now;
    if (g_state == State::RUNNING) {
      uint8_t next = g_fase + 1;
      if (next > 3) {
        all_off(); g_state = State::WAITING_OP;
        pub_alarm("OP009_CICLO_FIN","Ciclo completado","INFO");
        pub_status();
        Serial.println("[BTN] FASE → ciclo completado, esperando operador");
      } else {
        set_fase(next);
        Serial.printf("[BTN] FASE → fase %d\n", next);
      }
    } else if (g_state == State::IDLE && g_sn[0]) {
      g_ciclo = 1; g_state = State::RUNNING;
      set_fase(1);
    }
  }

  // Botón CICLO → nuevo ciclo (operador confirmó)
  static uint32_t t_ciclo_db = 0;
  if (digitalRead(PIN_BTN_CICLO) == LOW && now-t_ciclo_db > 300 && !g_emergency) {
    t_ciclo_db = now;
    if (g_state == State::WAITING_OP) {
      g_ciclo++; g_state = State::RUNNING;
      set_fase(1);
      Serial.printf("[BTN] CICLO → ciclo %d iniciado\n", g_ciclo);
    }
  }

  // Teclado 4×4
  char key = keypad.getKey();
  if (key) {
    Serial.printf("[KP] '%c'\n", key);
    if (key >= '0' && key <= '9') {
      if (g_kp_buf.length() < 20) g_kp_buf += key;
    } else if (key == '#') {
      strncpy(g_sn, g_kp_buf.c_str(), sizeof(g_sn));
      g_kp_buf = "";
      Serial.printf("[KP] SN='%s'\n", g_sn);
    } else if (key == '*') {
      g_kp_buf = "";
    } else if (key == 'A' && g_state == State::IDLE) {
      // Inicio automático: si hay SN, arrancar
      if (g_sn[0]) {
        g_ciclo = 1; g_state = State::RUNNING;
        set_fase(1);
      } else {
        Serial.println("[KP] A: introduce SN primero (digits + #)");
      }
    } else if (key == 'B') {
      // STOP
      all_off(); g_state = State::IDLE;
      pub_status();
      Serial.println("[KP] B: STOP");
    } else if (key == 'C') {
      // Nuevo ciclo
      if (g_state == State::WAITING_OP) {
        g_ciclo++; g_state = State::RUNNING;
        set_fase(1);
        Serial.printf("[KP] C: Nuevo ciclo %d\n", g_ciclo);
      }
    } else if (key == 'D') {
      // Avanzar fase
      if (g_state == State::RUNNING) {
        uint8_t next = g_fase + 1;
        if (next > 3) {
          all_off(); g_state = State::WAITING_OP;
          pub_status();
        } else {
          set_fase(next);
        }
      }
    }
  }

  // Leer DS18B20 cada 500ms
  if (now - t_temp >= 500) {
    t_temp = now;
    ds18b20.requestTemperatures();
    float t = ds18b20.getTempCByIndex(0);
    if (t > -55.0f && t < 100.0f) g_temp = t;
  }

  // Heartbeat cada 10s
  if (now - t_hb >= 10000) { t_hb = now; pub_heartbeat(); }

  // Telemetría cada 2s (solo si está activo)
  if (now - t_tel >= 2000 && g_state != State::IDLE) {
    t_tel = now; pub_telemetry();
  }

  // Actualizar LCD cada 1s
  if (now - t_lcd >= 1000) { t_lcd = now; lcd_update(); }

  // Blink LEDs cada 500ms
  if (now - t_blink >= 500) {
    t_blink = now; blink_st = !blink_st; leds_update();
  }

  // Builtin LED heartbeat visual
  static uint32_t t_bl = 0;
  if (now - t_bl >= 2000) {
    t_bl = now;
    digitalWrite(PIN_BUILTIN_LED, !digitalRead(PIN_BUILTIN_LED));
  }
}
