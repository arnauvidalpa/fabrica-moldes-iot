// ============================================================
// include/config.h
// Configuración central del sistema.
// ÚNICO archivo que necesitas revisar para ajustar broker,
// credenciales, parámetros PID, etc.
// Versión: 1.2  |  Fecha: 2026-02-18
// ============================================================
#pragma once

#include <cstring>   // strcmp, strlcpy, memcpy
#include <cstdio>    // snprintf, printf
#include <cstdint>   // uint8_t, uint32_t…

// ── Guard: si no llega por build_flags, define aquí ─────────
#ifndef MACHINE_ID
  #define MACHINE_ID   "OP003"
#endif
#ifndef MACHINE_NAME
  #define MACHINE_NAME "Disolucion_Soportes"
#endif

// ── MQTT Broker ─────────────────────────────────────────────
#define MQTT_BROKER            "192.168.1.100"
#define MQTT_PORT              1883
#define MQTT_USER              "fabrica"       // "" si sin autenticación
#define MQTT_PASS              "fab2026"
#define MQTT_QOS               1
#define MQTT_KEEPALIVE_S       60
#define MQTT_RECONNECT_MAX_MS  30000UL
#define MQTT_BUF_SIZE          2048

// ── Topics ───────────────────────────────────────────────────
//   Se componen automáticamente con el MACHINE_ID del entorno
#define _BASE               "fabrica/maquinas/" MACHINE_ID
#define TOPIC_TELEMETRY     _BASE "/telemetry"
#define TOPIC_STATUS        _BASE "/status"
#define TOPIC_HEARTBEAT     _BASE "/heartbeat"
#define TOPIC_ALARM         _BASE "/alarm"
#define TOPIC_CMD_ALL       _BASE "/cmd/#"      // wildcard para subscribe
#define TOPIC_CMD_RECETA    _BASE "/cmd/receta"
#define TOPIC_CMD_START     _BASE "/cmd/start"
#define TOPIC_CMD_STOP      _BASE "/cmd/stop"
#define TOPIC_CMD_EMERG     _BASE "/cmd/emergency"
#define TOPIC_CMD_FASE      _BASE "/cmd/fase"
#define TOPIC_CMD_PID_SP    _BASE "/cmd/pid_setpoint"
#define TOPIC_CMD_CICLO     _BASE "/cmd/nuevo_ciclo"
#define TOPIC_CMD_LLENADO   _BASE "/cmd/llenado"
#define TOPIC_RECETA_ACTIVA "fabrica/recetas/" MACHINE_ID "/activa"
#define TOPIC_SYS_ALERTAS   "fabrica/sistema/alertas"

// ── Tiempos ──────────────────────────────────────────────────
#define HEARTBEAT_INTERVAL_MS   10000UL   // 10 s
#define TELEMETRY_INTERVAL_MS    2000UL   // 2 s
#define LCD_REFRESH_MS           1000UL   // 1 s
#define WATCHDOG_TIMEOUT_S         30     // WDT reset

// ── LCD I2C ──────────────────────────────────────────────────
#define LCD_ADDR   0x27    // Prueba también 0x3F si no arranca
#define LCD_COLS   20
#define LCD_ROWS    4

// ── PID (solo OP006/OP010) ───────────────────────────────────
#define PID_KP                  2.0f
#define PID_KI                  0.5f
#define PID_KD                  0.1f
#define PID_SAMPLE_MS           500
#define PID_OUT_MIN             0.0f
#define PID_OUT_MAX           100.0f
#define TEMP_SP_DEFAULT         65.0f    // °C

// ── NaOH (OP003) ─────────────────────────────────────────────
#define NAOH_KG_MAX_DEFAULT     0.08f    // kg disueltos / litro

// ── LittleFS ─────────────────────────────────────────────────
#define FS_RECETA_FILE   "/receta.json"
#define FS_STATE_FILE    "/state.json"

// ── OTA ──────────────────────────────────────────────────────
#define OTA_HTTP_USER    "admin"
#define OTA_HTTP_PASS    "ota2026"
#define OTA_HTTP_PORT    80

// ── WiFiManager ──────────────────────────────────────────────
#define WM_AP_NAME       "Fabrica_" MACHINE_ID
#define WM_AP_PASS       "setup1234"
#define WM_TIMEOUT_S     180

// ── PWM bomba ────────────────────────────────────────────────
#define PWM_CHANNEL      0
#define PWM_FREQ_HZ      5000
#define PWM_RESOLUTION   8     // 8 bits → 0-255
#define PIN_BUILTIN_LED  2

// ── Debug serie ──────────────────────────────────────────────
#define DEBUG_SERIAL  1
#if DEBUG_SERIAL
  #define DBG(x)    Serial.print(x)
  #define DBGLN(x)  Serial.println(x)
  #define DBGF(...) Serial.printf(__VA_ARGS__)
#else
  #define DBG(x)
  #define DBGLN(x)
  #define DBGF(...)
#endif
