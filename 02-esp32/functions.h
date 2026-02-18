// ============================================================
// include/functions.h
// Estructuras de datos, constantes de estado, prototipos y
// macros inline compartidas por todo el firmware.
// Versión: 1.2  |  Fecha: 2026-02-18
// ============================================================
#pragma once

#include <Arduino.h>
#include <ArduinoJson.h>
#include "config.h"
#include "pins.h"

// ─────────────────────────────────────────────────────────────
//  ESTADO DE LA MÁQUINA
// ─────────────────────────────────────────────────────────────
enum class MachineState : uint8_t {
    IDLE        = 0,   // En espera de orden
    WAITING_OP  = 1,   // Esperando acción del operario (luz parpadea)
    RUNNING     = 2,   // Ciclo activo
    PAUSED      = 3,   // Pausa manual
    ALARM       = 4,   // Alarma no crítica
    EMERGENCY   = 5    // Parada de emergencia (requiere reset)
};

// Variables de estado globales (definidas en main.cpp)
extern MachineState  g_state;
extern volatile bool g_emergency;
extern char          g_sn[32];         // Serial Number pieza en proceso
extern char          g_op_activa[8];   // "OP006" o "OP010" para máquina secado
extern uint8_t       g_ciclo_actual;
extern uint8_t       g_ciclo_total;
extern uint8_t       g_fase_actual;

// Variables consumibles / sensor
extern float g_naoh_kg_acum;   // kg NaOH acumulados en la solución (OP003)
extern float g_pla_kg_pieza;   // kg PLA que disuelve la pieza actual (OP003)
extern float g_temp_actual;    // °C temperatura sensor
extern float g_temp_setpoint;  // °C consigna PID
extern float g_pid_output;     // salida PID 0-100

// ─────────────────────────────────────────────────────────────
//  ESTRUCTURA DE RECETA
// ─────────────────────────────────────────────────────────────
#define MAX_CICLOS 24

struct CicloReceta {
    uint16_t t_bombeo_s  = 0;
    uint8_t  bomba_pct   = 0;
    uint16_t t_aire_s    = 0;
    uint16_t t_us_s      = 0;
    float    temp_sp     = TEMP_SP_DEFAULT;
    uint16_t t_calor_s   = 0;
    uint16_t t_venturi_s = 0;
    uint16_t t_vacio_s   = 0;
    uint8_t  n_pulsos    = 0;
    uint16_t t_purga_ms  = 0;
    bool     us_on       = false;
    bool     bomba_on    = false;
    char     tipo[20]    = "";   // "PURGA","CALENTAMIENTO","VACIO","AGUA","ACIDO_ACETICO",…
    char     desc[40]    = "";
};

struct Receta {
    char       receta_id[32]     = "SIN_RECETA";
    uint8_t    num_ciclos        = 0;
    uint8_t    repeticiones      = 1;
    uint8_t    num_valvulas      = 4;
    float      naoh_kg_max       = NAOH_KG_MAX_DEFAULT;
    float      t_ciclo_h         = 4.0f;
    CicloReceta ciclos[MAX_CICLOS];
};

extern Receta g_receta;

// ─────────────────────────────────────────────────────────────
//  HELPERS INLINE
// ─────────────────────────────────────────────────────────────

// Relés activo-LOW (HIGH = apagado, LOW = encendido)
inline void relay_on (int pin) { if (pin >= 0) digitalWrite(pin, LOW);  }
inline void relay_off(int pin) { if (pin >= 0) digitalWrite(pin, HIGH); }
inline bool relay_is_on(int pin) {
    return (pin >= 0) && (digitalRead(pin) == LOW);
}

// Estado → string (para JSON y LCD)
inline const char* state_str(MachineState s) {
    switch (s) {
        case MachineState::IDLE:       return "IDLE";
        case MachineState::WAITING_OP: return "WAITING_OP";
        case MachineState::RUNNING:    return "RUNNING";
        case MachineState::PAUSED:     return "PAUSED";
        case MachineState::ALARM:      return "ALARM";
        case MachineState::EMERGENCY:  return "EMERGENCY";
        default:                       return "UNKNOWN";
    }
}

// Helpers de identificación de máquina en tiempo de ejecución
inline bool is_op003() { return strcmp(MACHINE_ID, "OP003") == 0; }
inline bool is_op005() { return strcmp(MACHINE_ID, "OP005") == 0; }
inline bool is_op006() { return strcmp(MACHINE_ID, "OP006") == 0; }
inline bool is_op009() { return strcmp(MACHINE_ID, "OP009") == 0; }

// ─────────────────────────────────────────────────────────────
//  MACRO WAIT_MS  – espera no bloqueante
//  Llama a mqtt_loop(), led_update(), keypad_handle()
//  durante la espera y aborta si hay emergencia.
// ─────────────────────────────────────────────────────────────
// Declaraciones adelantadas que necesita la macro
void mqtt_loop();
void led_update();
void keypad_handle();

#define WAIT_MS(ms)                                        \
    do {                                                   \
        uint32_t _wt = millis();                           \
        while (millis() - _wt < (uint32_t)(ms)) {         \
            mqtt_loop();                                   \
            led_update();                                  \
            keypad_handle();                               \
            esp_task_wdt_reset();                          \
            if (g_emergency) return;                       \
            vTaskDelay(pdMS_TO_TICKS(5));                  \
        }                                                  \
    } while (0)

// ─────────────────────────────────────────────────────────────
//  PROTOTIPOS – todas las funciones implementadas en main.cpp
// ─────────────────────────────────────────────────────────────

// Arranque
void init_pins();

// LittleFS
bool fs_init();
bool fs_save_receta(const Receta& r);
bool fs_load_receta(Receta& r);
bool fs_save_state();
bool fs_load_state();

// MQTT
void mqtt_setup();
void mqtt_loop();
void mqtt_reconnect();
void mqtt_publish_heartbeat();
void mqtt_publish_telemetry();
void mqtt_publish_status();
void mqtt_publish_alarm(const char* code, const char* msg,
                        const char* nivel = "CRIT");
void mqtt_callback(char* topic, byte* payload, unsigned int length);

// Comandos MQTT / teclado
void cmd_start(JsonObjectConst obj);
void cmd_stop();
void cmd_emergency();
void cmd_load_receta(JsonObjectConst obj);
void cmd_set_fase(JsonObjectConst obj);
void cmd_set_pid_sp(JsonObjectConst obj);
void cmd_nuevo_ciclo();
void cmd_llenado(JsonObjectConst obj);

// Máquina de estados
void state_machine_run();
void run_cycle_op003();
void run_cycle_op005();
void run_cycle_op006();
void run_cycle_op009();

// Actuadores
void set_valve(uint8_t n, bool on);
void set_all_valves(bool on);
void set_bomba_pct(uint8_t pct);
void set_aire(bool on);
void set_ultrasonidos(bool on);
void set_venturi(bool on);
void set_calefactor(bool on);
void safe_shutdown();

// Sensores
float read_temperature();

// LEDs
void led_set_state(MachineState s);
void led_update();

// LCD
void lcd_init();
void lcd_show_status();
void lcd_show_cycle(uint8_t cur, uint8_t tot, const char* tipo = "");
void lcd_show_temp(float actual, float sp);
void lcd_show_alarm(const char* msg);
void lcd_clear_row(uint8_t row);

// Teclado
void keypad_handle();

// Utilidades
String get_chip_id();
String build_client_id();
