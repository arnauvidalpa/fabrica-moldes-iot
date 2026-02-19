/*
 * sketch.ino  –  OP003 Disolución Soportes NaOH
 * Sketch AUTÓNOMO para Wokwi (sin PlatformIO).
 * Simula el comportamiento del firmware real:
 *   - Publica telemetría MQTT cada 2s
 *   - Suscribe a cmd/start, cmd/stop, cmd/emergency
 *   - Controla LEDs (relés simulados)
 *   - Lee pulsadores y teclado 4×4
 *   - Muestra estado en LCD 20×4
 *
 * BROKER: cambia MQTT_BROKER a la IP de tu PC con Mosquitto
 * ─────────────────────────────────────────────────────────────
 * Pines (idénticos a pins.h v1.2 – OP003):
 *   PIN_VALV_1=26  PIN_VALV_2=27  PIN_VALV_3=14  PIN_VALV_4=12
 *   PIN_BOMBA_PWM=25  PIN_AIRE=33  PIN_ULTRASONIDOS=32
 *   PIN_BTN_FASE=18  PIN_BTN_EMERG=19  PIN_BTN_CICLO=5
 *   PIN_LED_ESPERA=21  PIN_LED_ACTIVO=22  PIN_LED_ERROR=23
 *   PIN_SDA=4  PIN_SCL=15
 *   KP_ROW:{13,36,39,34}  KP_COL:{35,16,17,2}
 */

#include <Arduino.h>
#include <WiFi.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <Keypad.h>

// ── CONFIGURA AQUÍ ────────────────────────────────────────────
#define MACHINE_ID     "OP003"
#define WIFI_SSID      "Wokwi-GUEST"   // red WiFi Wokwi (sin contraseña)
#define WIFI_PASS      ""
#define MQTT_BROKER    "192.168.1.100"  // ← IP de tu PC con Mosquitto
#define MQTT_PORT      1883
#define MQTT_USER      "fabrica"
#define MQTT_PASS      "fab2026"

// ── Pines ─────────────────────────────────────────────────────
#define PIN_VALV_1       26
#define PIN_VALV_2       27
#define PIN_VALV_3       14
#define PIN_VALV_4       12
#define PIN_BOMBA_PWM    25
#define PIN_AIRE         33
#define PIN_ULTRASONIDOS 32
#define PIN_BTN_FASE     18
#define PIN_BTN_EMERG    19
#define PIN_BTN_CICLO     5
#define PIN_LED_ESPERA   21
#define PIN_LED_ACTIVO   22
#define PIN_LED_ERROR    23
#define PIN_SDA           4
#define PIN_SCL          15
#define PIN_BUILTIN_LED   2
#define PIN_BOMBA_PWM_CH  0

// ── Teclado 4×4 ───────────────────────────────────────────────
const byte KP_ROWS = 4, KP_COLS = 4;
char keymap[KP_ROWS][KP_COLS] = {
  {'1','2','3','A'},{'4','5','6','B'},
  {'7','8','9','C'},{'*','0','#','D'}
};
byte rowPins[KP_ROWS] = {13, 36, 39, 34};
// Nota: evitamos GPIO0 porque es pin de arranque (strapping) y puede dejar
// al ESP32 en modo bootloader en Wokwi, impidiendo que inicie el sketch.
byte colPins[KP_COLS] = {35, 16, 17,  2};
Keypad keypad(makeKeymap(keymap), rowPins, colPins, KP_ROWS, KP_COLS);

// ── Topics MQTT ───────────────────────────────────────────────
#define _BASE          "fabrica/maquinas/" MACHINE_ID
#define T_TELEMETRY    _BASE "/telemetry"
#define T_STATUS       _BASE "/status"
#define T_HEARTBEAT    _BASE "/heartbeat"
#define T_ALARM        _BASE "/alarm"
#define T_CMD_ALL      _BASE "/cmd/#"
#define T_CMD_START    _BASE "/cmd/start"
#define T_CMD_STOP     _BASE "/cmd/stop"
#define T_CMD_EMERG    _BASE "/cmd/emergency"
#define T_CMD_FASE     _BASE "/cmd/fase"
#define T_SYS_ALARMS   "fabrica/sistema/alertas"

// ── Objetos ───────────────────────────────────────────────────
WiFiClient    wifiClient;
PubSubClient  mqtt(wifiClient);
LiquidCrystal_I2C lcd(0x27, 20, 4);

// ── Estado global ─────────────────────────────────────────────
enum class State { IDLE, WAITING_OP, RUNNING, ALARM, EMERGENCY };
State     g_state       = State::IDLE;
bool      g_emergency   = false;
char      g_sn[32]      = "";
uint8_t   g_ciclo       = 0;
uint8_t   g_ciclo_total = 12;
float     g_naoh_acum   = 0.0f;
bool      g_valv[4]     = {false,false,false,false};
uint8_t   g_bomba_pct   = 0;
bool      g_aire_on     = false;
bool      g_us_on       = false;
String    g_kp_buf      = "";

// ── Timers ───────────────────────────────────────────────────
uint32_t t_hb=0, t_tel=0, t_lcd=0, t_blink=0, t_mqtt=0;
bool     blink_st = false;

// ── Helpers ───────────────────────────────────────────────────
void relay_on (int p) { if (p>=0) digitalWrite(p, LOW);  }
void relay_off(int p) { if (p>=0) digitalWrite(p, HIGH); }
bool relay_is_on(int p) { return p>=0 && digitalRead(p)==LOW; }

void bomba_pwm_init() {
#if defined(ESP_ARDUINO_VERSION_MAJOR) && ESP_ARDUINO_VERSION_MAJOR >= 3
  ledcAttach(PIN_BOMBA_PWM, 5000, 8);
#else
  ledcSetup(PIN_BOMBA_PWM_CH, 5000, 8);
  ledcAttachPin(PIN_BOMBA_PWM, PIN_BOMBA_PWM_CH);
#endif
}

void bomba_pwm_write(uint8_t duty) {
#if defined(ESP_ARDUINO_VERSION_MAJOR) && ESP_ARDUINO_VERSION_MAJOR >= 3
  ledcWrite(PIN_BOMBA_PWM, duty);
#else
  ledcWrite(PIN_BOMBA_PWM_CH, duty);
#endif
}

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

// ── Actuadores ────────────────────────────────────────────────
void set_valve(uint8_t n, bool on) {
  int pins[] = {PIN_VALV_1, PIN_VALV_2, PIN_VALV_3, PIN_VALV_4};
  if (n>=1 && n<=4) { on ? relay_on(pins[n-1]) : relay_off(pins[n-1]); g_valv[n-1]=on; }
}
void all_off() {
  for (int i=1;i<=4;i++) set_valve(i,false);
  relay_off(PIN_BOMBA_PWM); bomba_pwm_write(0); g_bomba_pct=0;
  relay_off(PIN_AIRE);  g_aire_on=false;
  relay_off(PIN_ULTRASONIDOS); g_us_on=false;
}
void set_bomba(uint8_t pct) {
  g_bomba_pct = pct>100?100:pct;
  bomba_pwm_write((uint32_t)g_bomba_pct*255/100);
}
void set_aire(bool on)  { on?relay_on(PIN_AIRE):relay_off(PIN_AIRE);  g_aire_on=on; }
void set_us(bool on)    { on?relay_on(PIN_ULTRASONIDOS):relay_off(PIN_ULTRASONIDOS); g_us_on=on; }

// ── LCD ──────────────────────────────────────────────────────
void lcd_update() {
  lcd.setCursor(0,0); lcd.printf("%-12s%-8s", MACHINE_ID, g_sn[0]?g_sn:"---     ");
  lcd.setCursor(0,1); lcd.printf("Estado: %-12s", state_str(g_state));
  lcd.setCursor(0,2); lcd.printf("Ciclo:%2d/%-2d NaOH:%.2f", g_ciclo, g_ciclo_total, g_naoh_acum);
  lcd.setCursor(0,3);
  lcd.printf("V%d%d%d%d B:%3d%% A:%d US:%d",
    g_valv[0],g_valv[1],g_valv[2],g_valv[3],
    g_bomba_pct, g_aire_on, g_us_on);
}

// ── LEDs de estado ───────────────────────────────────────────
void leds_update() {
  digitalWrite(PIN_LED_ESPERA, g_state==State::WAITING_OP && blink_st ? HIGH : LOW);
  digitalWrite(PIN_LED_ACTIVO, g_state==State::RUNNING   ? HIGH : LOW);
  digitalWrite(PIN_LED_ERROR,  g_state==State::EMERGENCY || g_state==State::ALARM
                                ? (blink_st?HIGH:LOW) : LOW);
}

// ── MQTT Publish ─────────────────────────────────────────────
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
    "\"estado\":\"%s\",\"ciclo_actual\":%d,\"ciclo_total\":%d,"
    "\"valvulas\":[%d,%d,%d,%d],\"bomba_pct\":%d,"
    "\"aire_on\":%s,\"us_on\":%s,\"naoh_kg_acum\":%.3f}",
    g_sn, millis(), state_str(g_state),
    g_ciclo, g_ciclo_total,
    g_valv[0],g_valv[1],g_valv[2],g_valv[3],
    g_bomba_pct,
    g_aire_on?"true":"false", g_us_on?"true":"false",
    g_naoh_acum);
  mqtt.publish(T_TELEMETRY, buf, false);
}

void pub_alarm(const char* code, const char* msg_, const char* nivel="CRIT") {
  char buf[256];
  snprintf(buf,sizeof(buf),
    "{\"origen\":\"" MACHINE_ID "\",\"nivel\":\"%s\","
    "\"code\":\"%s\",\"msg\":\"%s\",\"ts\":%lu,\"sn\":\"%s\"}",
    nivel, code, msg_, millis(), g_sn);
  mqtt.publish(T_ALARM, buf, false);
  mqtt.publish(T_SYS_ALARMS, buf, false);
}

void pub_status() {
  char buf[256];
  snprintf(buf,sizeof(buf),
    "{\"machine\":\"" MACHINE_ID "\",\"estado\":\"%s\","
    "\"sn\":\"%s\",\"ciclo_actual\":%d,\"ciclo_total\":%d}",
    state_str(g_state), g_sn, g_ciclo, g_ciclo_total);
  mqtt.publish(T_STATUS, buf, true);
}

// ── MQTT Callback ─────────────────────────────────────────────
void mqtt_cb(char* topic, byte* payload, unsigned int length) {
  char buf[512];
  uint16_t len = length < 511 ? length : 511;
  memcpy(buf, payload, len); buf[len]='\0';
  Serial.printf("[MQTT↓] %s | %s\n", topic, buf);

  JsonDocument doc;
  bool json_ok = (deserializeJson(doc, buf) == DeserializationError::Ok);

  if (strstr(topic, "/cmd/stop")) {
    all_off(); g_state=State::IDLE;
    pub_status(); Serial.println("[CMD] STOP");
    return;
  }
  if (strstr(topic, "/cmd/emergency")) {
    g_emergency=true; all_off(); g_state=State::EMERGENCY;
    pub_alarm("EMERGENCY","Parada de emergencia");
    pub_status(); Serial.println("[CMD] EMERGENCY");
    return;
  }
  if (strstr(topic, "/cmd/start") && json_ok) {
    strncpy(g_sn, doc["sn"]|"SN_WOKWI", sizeof(g_sn));
    float pla_kg = doc["pla_kg"]|0.0f;
    g_naoh_acum += pla_kg;
    g_ciclo=0; g_ciclo_total=12;
    g_state=State::WAITING_OP;
    pub_status();
    Serial.printf("[CMD] START sn=%s pla=%.3f\n", g_sn, pla_kg);
    // Simular ciclo sencillo: activar valvulas en secuencia
    return;
  }
  if (strstr(topic, "/cmd/fase")) {
    if (g_state==State::WAITING_OP) {
      g_state=State::RUNNING;
      g_ciclo++;
      // Demo: abrir válvula según ciclo
      set_valve((g_ciclo-1)%4+1, true);
      set_bomba(80); set_us(true); set_aire(false);
      pub_status();
    }
    return;
  }
}

// ── MQTT Reconnect ────────────────────────────────────────────
void mqtt_reconnect() {
  if (WiFi.status()!=WL_CONNECTED) return;
  if (mqtt.connected()) return;
  uint32_t now=millis();
  if (now-t_mqtt < 5000) return;
  t_mqtt=now;
  String cid = String(MACHINE_ID) + "_" + String((uint32_t)ESP.getEfuseMac(), HEX);
  Serial.printf("[MQTT] Conectando a %s como %s...\n", MQTT_BROKER, cid.c_str());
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

// ── SETUP ─────────────────────────────────────────────────────
void setup() {
  Serial.begin(115200);
  Serial.println("\n=== " MACHINE_ID " – Wokwi Simulator ===");

  // Pines relés (activo LOW)
  int relays[] = {PIN_VALV_1,PIN_VALV_2,PIN_VALV_3,PIN_VALV_4,
                  PIN_AIRE,PIN_ULTRASONIDOS};
  for (int p : relays) { pinMode(p, OUTPUT); digitalWrite(p, HIGH); }

  // LEDs
  int leds[] = {PIN_LED_ESPERA,PIN_LED_ACTIVO,PIN_LED_ERROR,PIN_BUILTIN_LED};
  for (int p : leds) { pinMode(p, OUTPUT); digitalWrite(p, LOW); }

  // Botones
  int btns[] = {PIN_BTN_FASE, PIN_BTN_EMERG, PIN_BTN_CICLO};
  for (int p : btns) pinMode(p, INPUT_PULLUP);

  // PWM bomba
  bomba_pwm_init();
  bomba_pwm_write(0);

  // I2C + LCD
  Wire.begin(PIN_SDA, PIN_SCL);
  lcd.init(); lcd.backlight(); lcd.clear();
  lcd.setCursor(0,0); lcd.print(MACHINE_ID " – Wokwi     ");
  lcd.setCursor(0,1); lcd.print("Conectando WiFi...  ");

  // WiFi
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  Serial.print("[WiFi] Conectando");
  uint32_t t0=millis();
  while (WiFi.status()!=WL_CONNECTED && millis()-t0<15000) {
    delay(500); Serial.print(".");
  }
  if (WiFi.status()==WL_CONNECTED) {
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
  Serial.println("[SETUP] Listo.\n");
}

// ── LOOP ──────────────────────────────────────────────────────
void loop() {
  mqtt_reconnect();
  if (mqtt.connected()) mqtt.loop();

  uint32_t now=millis();

  // Emergencia botón
  if (digitalRead(PIN_BTN_EMERG)==LOW && !g_emergency) {
    g_emergency=true; all_off(); g_state=State::EMERGENCY;
    pub_alarm("BTN_EMERG","Boton emergencia fisico");
    pub_status();
    Serial.println("[BTN] EMERGENCY físico");
    delay(300);
  }

  // Botón FASE
  static uint32_t t_fase_db=0;
  if (digitalRead(PIN_BTN_FASE)==LOW && now-t_fase_db>300 && !g_emergency) {
    t_fase_db=now;
    if (g_state==State::WAITING_OP) {
      g_state=State::RUNNING; g_ciclo++;
      set_valve((g_ciclo-1)%4+1, true);
      set_bomba(80); set_us(true);
      pub_status();
      Serial.printf("[BTN] FASE → ciclo %d\n", g_ciclo);
    } else if (g_state==State::RUNNING && g_ciclo>=g_ciclo_total) {
      all_off(); g_state=State::IDLE;
      pub_alarm("OP003_FIN","Ciclo completado","INFO");
      pub_status();
    }
  }

  // Botón CICLO
  static uint32_t t_ciclo_db=0;
  if (digitalRead(PIN_BTN_CICLO)==LOW && now-t_ciclo_db>300 && !g_emergency) {
    t_ciclo_db=now;
    if (g_state==State::IDLE || g_state==State::WAITING_OP) {
      g_state=State::RUNNING;
      pub_status();
    }
    Serial.println("[BTN] CICLO");
  }

  // Teclado
  char key = keypad.getKey();
  if (key) {
    Serial.printf("[KP] '%c'\n", key);
    if (key>='0' && key<='9') { if(g_kp_buf.length()<20) g_kp_buf+=key; }
    else if (key=='#') {
      strncpy(g_sn, g_kp_buf.c_str(), sizeof(g_sn));
      g_kp_buf="";
      Serial.printf("[KP] SN='%s'\n", g_sn);
    }
    else if (key=='*') g_kp_buf="";
    else if (key=='A' && g_sn[0] && g_state==State::IDLE) {
      g_ciclo=0; g_ciclo_total=12;
      g_state=State::WAITING_OP;
      pub_status();
    }
    else if (key=='B') { all_off(); g_state=State::IDLE; pub_status(); }
    else if (key=='D' && g_state==State::WAITING_OP) {
      g_state=State::RUNNING; g_ciclo++;
      set_valve((g_ciclo-1)%4+1, true);
      set_bomba(80); set_us(true);
      pub_status();
    }
  }

  // Heartbeat
  if (now-t_hb >= 10000) { t_hb=now; pub_heartbeat(); }

  // Telemetría
  if (now-t_tel >= 2000 && g_state!=State::IDLE) {
    t_tel=now; pub_telemetry();
  }

  // LCD
  if (now-t_lcd >= 1000) { t_lcd=now; lcd_update(); }

  // Blink
  if (now-t_blink >= 500) { t_blink=now; blink_st=!blink_st; leds_update(); }

  // Builtin LED heartbeat
  static uint32_t t_bl=0;
  if (now-t_bl>=2000) { t_bl=now; digitalWrite(PIN_BUILTIN_LED,!digitalRead(PIN_BUILTIN_LED)); }
}
