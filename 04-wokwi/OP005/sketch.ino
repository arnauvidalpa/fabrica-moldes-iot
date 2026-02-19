/*
 * sketch.ino  –  OP005 Aclarado (agua desionizada + ácido acético)
 * Sketch AUTÓNOMO para Wokwi.
 *
 * Pines (pins.h v1.2 – OP005):
 *   PIN_VALV_1=26 (agua)    PIN_VALV_2=27 (ácido acético)
 *   PIN_BOMBA_PWM=25        PIN_BOMBA_LLENADO=33
 *   PIN_AIRE=32             PIN_ULTRASONIDOS=14
 *   PIN_LUZ_OPERARIO=12
 *   PIN_BTN_FASE=18  PIN_BTN_EMERG=19  PIN_BTN_CICLO=5
 *   PIN_BTN_LLENADO=17
 *   PIN_LED_ESPERA=21  PIN_LED_ACTIVO=22  PIN_LED_ERROR=23
 *   PIN_SDA=4  PIN_SCL=15
 *   KP_ROW:{13,36,39,34}  KP_COL:{35,16,0,2}
 */

#include <Arduino.h>
#include <WiFi.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <Keypad.h>

#define MACHINE_ID    "OP005"
#define WIFI_SSID     "Wokwi-GUEST"
#define WIFI_PASS     ""
#define MQTT_BROKER   "192.168.1.100"   // ← IP de tu PC
#define MQTT_PORT     1883
#define MQTT_USER     "fabrica"
#define MQTT_PASS     "fab2026"

// Pines
#define PIN_VALV_1       26
#define PIN_VALV_2       27
#define PIN_BOMBA_PWM    25
#define PIN_BOMBA_LLENADO 33
#define PIN_AIRE         32
#define PIN_ULTRASONIDOS 14
#define PIN_LUZ_OPERARIO 12
#define PIN_BTN_FASE     18
#define PIN_BTN_EMERG    19
#define PIN_BTN_CICLO     5
#define PIN_BTN_LLENADO  17
#define PIN_LED_ESPERA   21
#define PIN_LED_ACTIVO   22
#define PIN_LED_ERROR    23
#define PIN_SDA           4
#define PIN_SCL          15
#define PIN_BUILTIN_LED   2

// Teclado
const byte KP_ROWS=4, KP_COLS=4;
char keymap[KP_ROWS][KP_COLS]={{'1','2','3','A'},{'4','5','6','B'},
                                {'7','8','9','C'},{'*','0','#','D'}};
byte rowPins[KP_ROWS]={13,36,39,34};
byte colPins[KP_COLS]={35,16, 0, 2};
Keypad keypad(makeKeymap(keymap),rowPins,colPins,KP_ROWS,KP_COLS);

// Topics
#define _BASE        "fabrica/maquinas/" MACHINE_ID
#define T_TELEMETRY  _BASE "/telemetry"
#define T_STATUS     _BASE "/status"
#define T_HEARTBEAT  _BASE "/heartbeat"
#define T_ALARM      _BASE "/alarm"
#define T_CMD_ALL    _BASE "/cmd/#"
#define T_SYS_ALARMS "fabrica/sistema/alertas"

WiFiClient   wifiClient;
PubSubClient mqtt(wifiClient);
LiquidCrystal_I2C lcd(0x27,20,4);

enum class State { IDLE, WAITING_OP, RUNNING, ALARM, EMERGENCY };
State   g_state      = State::IDLE;
bool    g_emergency  = false;
char    g_sn[32]     = "";
uint8_t g_ciclo      = 0;
uint8_t g_ciclo_total= 2;
bool    g_agua_on    = false;
bool    g_acido_on   = false;
bool    g_aire_on    = false;
bool    g_us_on      = false;
bool    g_luz_op_on  = false;
uint8_t g_bomba_pct  = 0;
String  g_kp_buf     = "";

uint32_t t_hb=0,t_tel=0,t_lcd=0,t_blink=0,t_mqtt=0;
bool     blink_st=false;

void relay_on (int p){if(p>=0)digitalWrite(p,LOW);}
void relay_off(int p){if(p>=0)digitalWrite(p,HIGH);}
bool relay_is_on(int p){return p>=0&&digitalRead(p)==LOW;}

const char* state_str(State s){
  switch(s){
    case State::IDLE:       return "IDLE";
    case State::WAITING_OP: return "WAITING_OP";
    case State::RUNNING:    return "RUNNING";
    case State::ALARM:      return "ALARM";
    case State::EMERGENCY:  return "EMERGENCY";
    default:                return "UNKNOWN";
  }
}

void all_off(){
  relay_off(PIN_VALV_1);       g_agua_on=false;
  relay_off(PIN_VALV_2);       g_acido_on=false;
  relay_off(PIN_BOMBA_LLENADO);
  relay_off(PIN_AIRE);         g_aire_on=false;
  relay_off(PIN_ULTRASONIDOS); g_us_on=false;
  relay_off(PIN_LUZ_OPERARIO); g_luz_op_on=false;
  ledcWrite(0,0);              g_bomba_pct=0;
}

void set_bomba(uint8_t pct){
  g_bomba_pct=pct>100?100:pct;
  ledcWrite(0,(uint32_t)g_bomba_pct*255/100);
}

void lcd_update(){
  lcd.setCursor(0,0);lcd.printf("%-12s%-8s",MACHINE_ID,g_sn[0]?g_sn:"---     ");
  lcd.setCursor(0,1);lcd.printf("Estado: %-12s",state_str(g_state));
  lcd.setCursor(0,2);lcd.printf("Ciclo:%d/%d Bom:%d%%   ",g_ciclo,g_ciclo_total,g_bomba_pct);
  lcd.setCursor(0,3);
  lcd.printf("Agua:%d Acid:%d US:%d ",g_agua_on,g_acido_on,g_us_on);
}

void leds_update(){
  digitalWrite(PIN_LED_ESPERA,g_state==State::WAITING_OP&&blink_st?HIGH:LOW);
  digitalWrite(PIN_LED_ACTIVO,g_state==State::RUNNING?HIGH:LOW);
  digitalWrite(PIN_LED_ERROR, (g_state==State::EMERGENCY||g_state==State::ALARM)&&blink_st?HIGH:LOW);
}

void pub_heartbeat(){
  char buf[256];
  snprintf(buf,sizeof(buf),
    "{\"ts\":%lu,\"uptime_s\":%lu,\"ip\":\"%s\","
    "\"rssi\":%d,\"state\":\"%s\",\"sn\":\"%s\","
    "\"heap\":%lu,\"machine\":\"" MACHINE_ID "\"}",
    millis(),millis()/1000UL,
    WiFi.localIP().toString().c_str(),
    WiFi.RSSI(),state_str(g_state),g_sn,
    (unsigned long)ESP.getFreeHeap());
  mqtt.publish(T_HEARTBEAT,buf,false);
}

void pub_telemetry(){
  char buf[512];
  snprintf(buf,sizeof(buf),
    "{\"machine\":\"" MACHINE_ID "\",\"sn\":\"%s\",\"ts\":%lu,"
    "\"estado\":\"%s\",\"ciclo_actual\":%d,\"ciclo_total\":%d,"
    "\"valv_agua_on\":%s,\"valv_acid_on\":%s,"
    "\"bomba_pct\":%d,\"aire_on\":%s,\"us_on\":%s}",
    g_sn,millis(),state_str(g_state),
    g_ciclo,g_ciclo_total,
    g_agua_on?"true":"false",g_acido_on?"true":"false",
    g_bomba_pct,g_aire_on?"true":"false",g_us_on?"true":"false");
  mqtt.publish(T_TELEMETRY,buf,false);
}

void pub_alarm(const char* code,const char* msg_,const char* nivel="CRIT"){
  char buf[256];
  snprintf(buf,sizeof(buf),
    "{\"origen\":\"" MACHINE_ID "\",\"nivel\":\"%s\","
    "\"code\":\"%s\",\"msg\":\"%s\",\"ts\":%lu,\"sn\":\"%s\"}",
    nivel,code,msg_,millis(),g_sn);
  mqtt.publish(T_ALARM,buf,false);
  mqtt.publish(T_SYS_ALARMS,buf,false);
}

void pub_status(){
  char buf[256];
  snprintf(buf,sizeof(buf),
    "{\"machine\":\"" MACHINE_ID "\",\"estado\":\"%s\","
    "\"sn\":\"%s\",\"ciclo_actual\":%d,\"ciclo_total\":%d}",
    state_str(g_state),g_sn,g_ciclo,g_ciclo_total);
  mqtt.publish(T_STATUS,buf,true);
}

void run_ciclo_demo(){
  // Demo: ciclo sencillo según tipo
  const char* tipo = (g_ciclo%2==1) ? "AGUA" : "ACIDO_ACETICO";
  if (strcmp(tipo,"AGUA")==0){
    relay_on(PIN_VALV_1);  g_agua_on=true;
    relay_off(PIN_VALV_2); g_acido_on=false;
  } else {
    relay_off(PIN_VALV_1); g_agua_on=false;
    relay_on(PIN_VALV_2);  g_acido_on=true;
  }
  // Señal luz operario
  relay_on(PIN_LUZ_OPERARIO); g_luz_op_on=true;
  set_bomba(70); g_aire_on=true; relay_on(PIN_AIRE);
  g_us_on=true;  relay_on(PIN_ULTRASONIDOS);
  pub_telemetry();
  Serial.printf("[OP005] Ciclo %d tipo=%s\n",g_ciclo,tipo);
}

void mqtt_cb(char* topic, byte* payload, unsigned int length){
  char buf[512];
  uint16_t len=length<511?length:511;
  memcpy(buf,payload,len);buf[len]='\0';
  Serial.printf("[MQTT↓] %s | %s\n",topic,buf);
  JsonDocument doc;
  bool jok=(deserializeJson(doc,buf)==DeserializationError::Ok);

  if(strstr(topic,"/cmd/stop")){
    all_off();g_state=State::IDLE;pub_status();return;
  }
  if(strstr(topic,"/cmd/emergency")){
    g_emergency=true;all_off();g_state=State::EMERGENCY;
    pub_alarm("EMERGENCY","Parada emergencia");pub_status();return;
  }
  if(strstr(topic,"/cmd/start")&&jok){
    strncpy(g_sn,doc["sn"]|"SN_WOKWI",sizeof(g_sn));
    g_ciclo=0;g_ciclo_total=2;
    g_state=State::WAITING_OP;
    relay_on(PIN_LUZ_OPERARIO);g_luz_op_on=true;
    pub_status();return;
  }
  if(strstr(topic,"/cmd/fase")){
    if(g_state==State::WAITING_OP){
      g_ciclo++;
      relay_off(PIN_LUZ_OPERARIO);g_luz_op_on=false;
      g_state=State::RUNNING;
      run_ciclo_demo();
      pub_status();
    }
    return;
  }
  if(strstr(topic,"/cmd/llenado")&&jok){
    bool on=doc["on"]|false;
    on?relay_on(PIN_BOMBA_LLENADO):relay_off(PIN_BOMBA_LLENADO);
    Serial.printf("[CMD] Llenado %s\n",on?"ON":"OFF");
    return;
  }
}

void mqtt_reconnect(){
  if(WiFi.status()!=WL_CONNECTED||mqtt.connected())return;
  uint32_t now=millis();if(now-t_mqtt<5000)return;t_mqtt=now;
  String cid=String(MACHINE_ID)+"_"+String((uint32_t)ESP.getEfuseMac(),HEX);
  if(mqtt.connect(cid.c_str(),MQTT_USER,MQTT_PASS,
                  T_ALARM,1,false,"{\"code\":\"LWT\",\"msg\":\"offline\"}")){
    Serial.println("[MQTT] Conectado ✓");
    mqtt.subscribe(T_CMD_ALL,1);
    pub_heartbeat();pub_status();
  } else {
    Serial.printf("[MQTT] Fallo rc=%d\n",mqtt.state());
  }
}

void setup(){
  Serial.begin(115200);
  Serial.println("\n=== " MACHINE_ID " – Wokwi Simulator ===");

  int relays[]={PIN_VALV_1,PIN_VALV_2,PIN_BOMBA_LLENADO,
                PIN_AIRE,PIN_ULTRASONIDOS,PIN_LUZ_OPERARIO};
  for(int p:relays){pinMode(p,OUTPUT);digitalWrite(p,HIGH);}

  int leds[]={PIN_LED_ESPERA,PIN_LED_ACTIVO,PIN_LED_ERROR,PIN_BUILTIN_LED};
  for(int p:leds){pinMode(p,OUTPUT);digitalWrite(p,LOW);}

  int btns[]={PIN_BTN_FASE,PIN_BTN_EMERG,PIN_BTN_CICLO,PIN_BTN_LLENADO};
  for(int p:btns)pinMode(p,INPUT_PULLUP);

  ledcSetup(0,5000,8);
  ledcAttachPin(PIN_BOMBA_PWM,0);
  ledcWrite(0,0);

  Wire.begin(PIN_SDA,PIN_SCL);
  lcd.init();lcd.backlight();lcd.clear();
  lcd.setCursor(0,0);lcd.print(MACHINE_ID " – Wokwi     ");
  lcd.setCursor(0,1);lcd.print("Conectando WiFi...  ");

  WiFi.begin(WIFI_SSID,WIFI_PASS);
  uint32_t t0=millis();
  while(WiFi.status()!=WL_CONNECTED&&millis()-t0<15000){delay(500);Serial.print(".");}
  if(WiFi.status()==WL_CONNECTED){
    Serial.printf("\n[WiFi] IP: %s\n",WiFi.localIP().toString().c_str());
    lcd.setCursor(0,1);lcd.printf("IP:%-17s",WiFi.localIP().toString().c_str());
  } else {
    Serial.println("\n[WiFi] Sin conexion");
    lcd.setCursor(0,1);lcd.print("WiFi: SIN CONEXION  ");
  }

  mqtt.setServer(MQTT_BROKER,MQTT_PORT);
  mqtt.setCallback(mqtt_cb);
  mqtt.setBufferSize(2048);
  mqtt.setKeepAlive(60);

  lcd.setCursor(0,2);lcd.print("Listo.              ");
  Serial.println("[SETUP] Listo.\n");
}

void loop(){
  mqtt_reconnect();
  if(mqtt.connected())mqtt.loop();
  uint32_t now=millis();

  // Emergencia
  if(digitalRead(PIN_BTN_EMERG)==LOW&&!g_emergency){
    g_emergency=true;all_off();g_state=State::EMERGENCY;
    pub_alarm("BTN_EMERG","Boton emergencia");pub_status();delay(300);
  }

  // Botón FASE
  static uint32_t t_fd=0;
  if(digitalRead(PIN_BTN_FASE)==LOW&&now-t_fd>300&&!g_emergency){
    t_fd=now;
    if(g_state==State::WAITING_OP){
      g_ciclo++;relay_off(PIN_LUZ_OPERARIO);g_luz_op_on=false;
      g_state=State::RUNNING;run_ciclo_demo();pub_status();
    }
  }

  // Llenado manual
  bool llen_btn=(digitalRead(PIN_BTN_LLENADO)==LOW);
  if(llen_btn)relay_on(PIN_BOMBA_LLENADO);
  else relay_off(PIN_BOMBA_LLENADO);

  // Teclado
  char key=keypad.getKey();
  if(key){
    if(key>='0'&&key<='9'){if(g_kp_buf.length()<20)g_kp_buf+=key;}
    else if(key=='#'){strncpy(g_sn,g_kp_buf.c_str(),sizeof(g_sn));g_kp_buf="";}
    else if(key=='*')g_kp_buf="";
    else if(key=='A'&&g_sn[0]&&g_state==State::IDLE){
      g_ciclo=0;g_ciclo_total=2;g_state=State::WAITING_OP;
      relay_on(PIN_LUZ_OPERARIO);g_luz_op_on=true;pub_status();
    }
    else if(key=='B'){all_off();g_state=State::IDLE;pub_status();}
    else if(key=='D'&&g_state==State::WAITING_OP){
      g_ciclo++;relay_off(PIN_LUZ_OPERARIO);g_luz_op_on=false;
      g_state=State::RUNNING;run_ciclo_demo();pub_status();
    }
  }

  if(now-t_hb>=10000){t_hb=now;pub_heartbeat();}
  if(now-t_tel>=2000&&g_state!=State::IDLE){t_tel=now;pub_telemetry();}
  if(now-t_lcd>=1000){t_lcd=now;lcd_update();}
  if(now-t_blink>=500){t_blink=now;blink_st=!blink_st;leds_update();}
  static uint32_t t_bl=0;
  if(now-t_bl>=2000){t_bl=now;digitalWrite(PIN_BUILTIN_LED,!digitalRead(PIN_BUILTIN_LED));}
}
