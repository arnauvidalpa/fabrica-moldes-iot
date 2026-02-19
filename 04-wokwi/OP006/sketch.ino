/*
 * sketch.ino  –  OP006 Secado Molde / OP010 Extracción Acetona
 * Sketch AUTÓNOMO para Wokwi.
 * Incluye simulación PID con DS18B20 (componente nativo Wokwi).
 *
 * Pines (pins.h v1.2 – OP006):
 *   PIN_CALEFACTOR=26  PIN_VALV_CALOR=27  PIN_VALV_PURGA=14
 *   PIN_VENTURI=12     PIN_VALV_CAMPANA=33
 *   PIN_TEMP_SENSOR=32 (DS18B20 OneWire)
 *   PIN_BTN_FASE=18  PIN_BTN_EMERG=19  PIN_BTN_CICLO=5
 *   PIN_LED_ESPERA=21  PIN_LED_ACTIVO=22  PIN_LED_ERROR=23
 *   PIN_LED_TEMP_OK=13
 *   PIN_SDA=4  PIN_SCL=15
 *   KP_ROW:{16,17,34,35}  KP_COL:{36,39,0,2}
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

#define MACHINE_ID    "OP006"
#define WIFI_SSID     "Wokwi-GUEST"
#define WIFI_PASS     ""
#define MQTT_BROKER   "192.168.1.100"   // ← IP de tu PC
#define MQTT_PORT     1883
#define MQTT_USER     "fabrica"
#define MQTT_PASS     "fab2026"

// Pines
#define PIN_CALEFACTOR   26
#define PIN_VALV_CALOR   27
#define PIN_VALV_PURGA   14
#define PIN_VENTURI      12
#define PIN_VALV_CAMPANA 33
#define PIN_TEMP_SENSOR  32
#define PIN_BTN_FASE     18
#define PIN_BTN_EMERG    19
#define PIN_BTN_CICLO     5
#define PIN_LED_ESPERA   21
#define PIN_LED_ACTIVO   22
#define PIN_LED_ERROR    23
#define PIN_LED_TEMP_OK  13
#define PIN_SDA           4
#define PIN_SCL          15
#define PIN_BUILTIN_LED   2

// PID simple (bang-bang con histéresis ±1°C)
#define PID_SP_DEFAULT   65.0f
#define PID_HYST          1.0f

// Teclado
const byte KP_ROWS=4,KP_COLS=4;
char keymap[KP_ROWS][KP_COLS]={{'1','2','3','A'},{'4','5','6','B'},
                                {'7','8','9','C'},{'*','0','#','D'}};
byte rowPins[KP_ROWS]={16,17,34,35};
byte colPins[KP_COLS]={36,39, 0, 2};
Keypad keypad(makeKeymap(keymap),rowPins,colPins,KP_ROWS,KP_COLS);

// DS18B20
OneWire           ow(PIN_TEMP_SENSOR);
DallasTemperature ds18b20(&ow);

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
State   g_state     = State::IDLE;
bool    g_emergency = false;
char    g_sn[32]    = "";
char    g_op[8]     = "OP006";
uint8_t g_ciclo     = 0;
uint8_t g_ciclo_total = 9;   // 3 fases × 3 repeticiones
float   g_temp      = 20.0f;
float   g_sp        = PID_SP_DEFAULT;
float   g_pid_out   = 0.0f;
bool    g_calef_on  = false;
bool    g_venturi_on= false;
bool    g_purga_on  = false;
bool    g_calor_on  = false;
bool    g_campana_on= false;
String  g_kp_buf    = "";
String  g_fase_tipo = "IDLE";

uint32_t t_hb=0,t_tel=0,t_lcd=0,t_blink=0,t_mqtt=0,t_temp=0;
bool     blink_st=false;

void relay_on (int p){if(p>=0)digitalWrite(p,LOW);}
void relay_off(int p){if(p>=0)digitalWrite(p,HIGH);}

const char* state_str(State s){
  switch(s){case State::IDLE:return "IDLE";case State::WAITING_OP:return "WAITING_OP";
    case State::RUNNING:return "RUNNING";case State::ALARM:return "ALARM";
    case State::EMERGENCY:return "EMERGENCY";default:return "UNKNOWN";}
}

void all_off(){
  relay_off(PIN_CALEFACTOR);   g_calef_on=false;
  relay_off(PIN_VALV_CALOR);   g_calor_on=false;
  relay_off(PIN_VALV_PURGA);   g_purga_on=false;
  relay_off(PIN_VENTURI);      g_venturi_on=false;
  relay_off(PIN_VALV_CAMPANA); g_campana_on=false;
  digitalWrite(PIN_LED_TEMP_OK,LOW);
  g_pid_out=0;
}

void pid_step(){
  // Bang-bang con histéresis
  if(g_temp < g_sp - PID_HYST){
    relay_on(PIN_CALEFACTOR);  g_calef_on=true;  g_pid_out=100.0f;
  } else if(g_temp >= g_sp + PID_HYST){
    relay_off(PIN_CALEFACTOR); g_calef_on=false; g_pid_out=0.0f;
  }
  bool at_sp=(g_temp>=g_sp-2.0f);
  digitalWrite(PIN_LED_TEMP_OK,at_sp?HIGH:LOW);
}

void lcd_update(){
  lcd.setCursor(0,0);lcd.printf("%-8s %s",MACHINE_ID,g_op);
  lcd.setCursor(0,1);lcd.printf("Estado: %-12s",state_str(g_state));
  lcd.setCursor(0,2);lcd.printf("T:%5.1f/%5.1f C   ",g_temp,g_sp);
  lcd.setCursor(0,3);lcd.printf("PID:%4.0f%% %s %s   ",
    g_pid_out,g_fase_tipo.substring(0,4).c_str(),
    g_calef_on?"CAL":"   ");
}

void leds_update(){
  digitalWrite(PIN_LED_ESPERA,g_state==State::WAITING_OP&&blink_st?HIGH:LOW);
  digitalWrite(PIN_LED_ACTIVO,g_state==State::RUNNING?HIGH:LOW);
  digitalWrite(PIN_LED_ERROR,(g_state==State::EMERGENCY||g_state==State::ALARM)
    &&blink_st?HIGH:LOW);
}

void pub_heartbeat(){
  char buf[256];
  snprintf(buf,sizeof(buf),
    "{\"ts\":%lu,\"uptime_s\":%lu,\"ip\":\"%s\","
    "\"rssi\":%d,\"state\":\"%s\",\"sn\":\"%s\","
    "\"heap\":%lu,\"machine\":\"" MACHINE_ID "\"}",
    millis(),millis()/1000UL,WiFi.localIP().toString().c_str(),
    WiFi.RSSI(),state_str(g_state),g_sn,(unsigned long)ESP.getFreeHeap());
  mqtt.publish(T_HEARTBEAT,buf,false);
}

void pub_telemetry(){
  char buf[512];
  snprintf(buf,sizeof(buf),
    "{\"machine\":\"" MACHINE_ID "\",\"sn\":\"%s\",\"ts\":%lu,"
    "\"estado\":\"%s\",\"op\":\"%s\","
    "\"ciclo_actual\":%d,\"ciclo_total\":%d,"
    "\"temp_actual\":%.1f,\"temp_sp\":%.1f,\"pid_out\":%.1f,"
    "\"calefactor_on\":%s,\"valv_calor_on\":%s,"
    "\"valv_purga_on\":%s,\"venturi_on\":%s}",
    g_sn,millis(),state_str(g_state),g_op,
    g_ciclo,g_ciclo_total,
    g_temp,g_sp,g_pid_out,
    g_calef_on?"true":"false",g_calor_on?"true":"false",
    g_purga_on?"true":"false",g_venturi_on?"true":"false");
  mqtt.publish(T_TELEMETRY,buf,false);
}

void pub_alarm(const char* code,const char* msg_,const char* nivel="CRIT"){
  char buf[256];
  snprintf(buf,sizeof(buf),
    "{\"origen\":\"" MACHINE_ID "\",\"nivel\":\"%s\","
    "\"code\":\"%s\",\"msg\":\"%s\",\"ts\":%lu}",
    nivel,code,msg_,millis());
  mqtt.publish(T_ALARM,buf,false);
  mqtt.publish(T_SYS_ALARMS,buf,false);
}

void pub_status(){
  char buf[256];
  snprintf(buf,sizeof(buf),
    "{\"machine\":\"" MACHINE_ID "\",\"estado\":\"%s\","
    "\"op\":\"%s\",\"sn\":\"%s\","
    "\"ciclo_actual\":%d,\"ciclo_total\":%d,"
    "\"temp_actual\":%.1f,\"temp_sp\":%.1f}",
    state_str(g_state),g_op,g_sn,g_ciclo,g_ciclo_total,g_temp,g_sp);
  mqtt.publish(T_STATUS,buf,true);
}

// Demo: una iteración de secuencia PURGA→CALENTAMIENTO→VACIO
void demo_fase(){
  uint8_t fase_en_ciclo = g_ciclo % 3;
  if(fase_en_ciclo==0){
    // PURGA: 5 pulsos de 200ms
    g_fase_tipo="PURGA";
    all_off();
    for(int p=0;p<5;p++){
      relay_on(PIN_VALV_PURGA);  g_purga_on=true;  pub_telemetry(); delay(200);
      relay_off(PIN_VALV_PURGA); g_purga_on=false; delay(100);
    }
    Serial.println("[OP006] PURGA completada");
  } else if(fase_en_ciclo==1){
    // CALENTAMIENTO: activar calefactor, PID en loop principal
    g_fase_tipo="CALOR";
    relay_on(PIN_VALV_CALOR); g_calor_on=true;
    Serial.printf("[OP006] CALENTAMIENTO SP=%.1f°C\n",g_sp);
    // PID se gestiona en loop()
  } else {
    // VACIO: Venturi
    g_fase_tipo="VACIO";
    all_off();
    relay_on(PIN_VENTURI);      g_venturi_on=true;
    relay_on(PIN_VALV_CAMPANA); g_campana_on=true;
    pub_telemetry();
    Serial.println("[OP006] VACIO activado");
  }
}

void mqtt_cb(char* topic,byte* payload,unsigned int length){
  char buf[512];
  uint16_t len=length<511?length:511;
  memcpy(buf,payload,len);buf[len]='\0';
  Serial.printf("[MQTT↓] %s | %s\n",topic,buf);
  JsonDocument doc;
  bool jok=(deserializeJson(doc,buf)==DeserializationError::Ok);

  if(strstr(topic,"/cmd/stop")){all_off();g_state=State::IDLE;pub_status();return;}
  if(strstr(topic,"/cmd/emergency")){
    g_emergency=true;all_off();g_state=State::EMERGENCY;
    pub_alarm("EMERGENCY","Parada emergencia");pub_status();return;
  }
  if(strstr(topic,"/cmd/start")&&jok){
    strncpy(g_sn,doc["sn"]|"SN_WOKWI",sizeof(g_sn));
    strncpy(g_op,doc["op"]|"OP006",sizeof(g_op));
    g_ciclo=0;g_ciclo_total=9;
    g_state=State::WAITING_OP;pub_status();return;
  }
  if(strstr(topic,"/cmd/fase")){
    if(g_state==State::WAITING_OP||g_state==State::RUNNING){
      g_ciclo++;g_state=State::RUNNING;
      demo_fase();pub_status();
    }
    return;
  }
  if(strstr(topic,"/cmd/pid_setpoint")&&jok){
    g_sp=doc["sp"]|PID_SP_DEFAULT;
    Serial.printf("[PID] Nuevo SP=%.1f°C\n",g_sp);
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
  } else Serial.printf("[MQTT] Fallo rc=%d\n",mqtt.state());
}

void setup(){
  Serial.begin(115200);
  Serial.println("\n=== " MACHINE_ID " – Wokwi Simulator ===");

  int relays[]={PIN_CALEFACTOR,PIN_VALV_CALOR,PIN_VALV_PURGA,
                PIN_VENTURI,PIN_VALV_CAMPANA};
  for(int p:relays){pinMode(p,OUTPUT);digitalWrite(p,HIGH);}

  int leds[]={PIN_LED_ESPERA,PIN_LED_ACTIVO,PIN_LED_ERROR,
              PIN_LED_TEMP_OK,PIN_BUILTIN_LED};
  for(int p:leds){pinMode(p,OUTPUT);digitalWrite(p,LOW);}

  int btns[]={PIN_BTN_FASE,PIN_BTN_EMERG,PIN_BTN_CICLO};
  for(int p:btns)pinMode(p,INPUT_PULLUP);

  // DS18B20
  ds18b20.begin();
  Serial.printf("[TEMP] DS18B20 sensores: %d\n",ds18b20.getDeviceCount());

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
  }

  mqtt.setServer(MQTT_BROKER,MQTT_PORT);
  mqtt.setCallback(mqtt_cb);
  mqtt.setBufferSize(2048);
  mqtt.setKeepAlive(60);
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
    if(g_state==State::WAITING_OP||g_state==State::IDLE){
      g_ciclo++;g_state=State::RUNNING;demo_fase();pub_status();
    }
  }

  // Botón CICLO
  static uint32_t t_cd=0;
  if(digitalRead(PIN_BTN_CICLO)==LOW&&now-t_cd>300&&!g_emergency){
    t_cd=now;
    if(g_state==State::IDLE){
      g_ciclo=0;g_ciclo_total=9;g_state=State::WAITING_OP;pub_status();
    }
  }

  // Teclado
  char key=keypad.getKey();
  if(key){
    if(key>='0'&&key<='9'){if(g_kp_buf.length()<20)g_kp_buf+=key;}
    else if(key=='#'){strncpy(g_sn,g_kp_buf.c_str(),sizeof(g_sn));g_kp_buf="";}
    else if(key=='*')g_kp_buf="";
    else if(key=='A'&&g_sn[0]&&g_state==State::IDLE){
      g_ciclo=0;g_ciclo_total=9;g_state=State::WAITING_OP;pub_status();
    }
    else if(key=='B'){all_off();g_state=State::IDLE;pub_status();}
    else if(key=='D'){g_ciclo++;demo_fase();pub_status();}
  }

  // Leer DS18B20 cada 500ms
  if(now-t_temp>=500){
    t_temp=now;
    ds18b20.requestTemperatures();
    float t=ds18b20.getTempCByIndex(0);
    if(t>-55.0f&&t<150.0f) g_temp=t;
    // PID si estamos en calentamiento
    if(g_state==State::RUNNING&&g_fase_tipo=="CALOR") pid_step();
  }

  if(now-t_hb>=10000){t_hb=now;pub_heartbeat();}
  if(now-t_tel>=2000&&g_state!=State::IDLE){t_tel=now;pub_telemetry();}
  if(now-t_lcd>=1000){t_lcd=now;lcd_update();}
  if(now-t_blink>=500){t_blink=now;blink_st=!blink_st;leds_update();}
  static uint32_t t_bl=0;
  if(now-t_bl>=2000){t_bl=now;digitalWrite(PIN_BUILTIN_LED,!digitalRead(PIN_BUILTIN_LED));}
}
