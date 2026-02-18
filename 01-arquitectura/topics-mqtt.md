fabrica/
├── maquinas/
│   ├── OP003/                          ← Disolución Soportes (ESP32 #1)
│   │   ├── telemetry                   ← JSON: {sn, fase, valvulas:[1,0,0,0], bomba_pct, aire_on, us_on, naoh_kg_acum, ts}
│   │   ├── status                      ← JSON: {estado:"IDLE|RUNNING|PAUSED|ALARM", fase:1|2, ciclo_actual, ciclo_total}
│   │   ├── cmd/receta                  ← JSON: receta completa (Node-RED → ESP32)
│   │   ├── cmd/start                   ← JSON: {sn, num_valvulas}
│   │   ├── cmd/stop                    ← payload: "STOP"
│   │   ├── cmd/emergency               ← payload: "EMERGENCY"
│   │   ├── cmd/fase                    ← JSON: {fase:2}  (operario confirma conexión molde)
│   │   ├── heartbeat                   ← JSON: {ts, uptime_s, ip, rssi}
│   │   └── alarm                       ← JSON: {code, msg, ts}
│   │
│   ├── OP005/                          ← Aclarado (ESP32 #2)
│   │   ├── telemetry                   ← JSON: {sn, ciclo_actual, bomba_pct, aire_on, us_on, tipo_ciclo:"AGUA|ACIDO", ts}
│   │   ├── status                      ← JSON: {estado, ciclo_actual, ciclo_total, luz_indicadora_on}
│   │   ├── cmd/receta
│   │   ├── cmd/start                   ← JSON: {sn}
│   │   ├── cmd/stop
│   │   ├── cmd/emergency
│   │   ├── cmd/llenado                 ← JSON: {on:true|false}  (pulso manual bomba llenado)
│   │   ├── heartbeat
│   │   └── alarm
│   │
│   ├── OP006/                          ← Secado Molde + OP010 (ESP32 #3)
│   │   ├── telemetry                   ← JSON: {sn, op:"OP006|OP010", fase, temp_actual, temp_sp, pid_out, valv_calor_on, valv_purga_on, valv_venturi_on, ts}
│   │   ├── status                      ← JSON: {estado, op_activa, ciclo_actual, ciclo_total}
│   │   ├── cmd/receta
│   │   ├── cmd/start                   ← JSON: {sn, op:"OP006|OP010"}
│   │   ├── cmd/stop
│   │   ├── cmd/emergency
│   │   ├── cmd/pid_setpoint            ← JSON: {sp:65.0}
│   │   ├── heartbeat
│   │   └── alarm
│   │
│   └── OP009/                          ← Disolución Molde (ESP32 #4)
│       ├── telemetry                   ← JSON: {sn, fase:1|2|3, temp_acetona, us_on, bomba_on, duracion_ciclo_s, ts}
│       ├── status                      ← JSON: {estado, fase, ciclo_actual, ciclo_total}
│       ├── cmd/receta
│       ├── cmd/start                   ← JSON: {sn, fase}
│       ├── cmd/stop
│       ├── cmd/emergency
│       ├── cmd/nuevo_ciclo             ← payload: "CYCLE"  (operario pide otro ciclo)
│       ├── heartbeat
│       └── alarm
│
├── tablet/                             ← Operaciones sin ESP32 (desde Dashboard)
│   ├── OP001/event                     ← JSON: {sn, ref, mat_inyeccion, mat_base, mat_soporte, abs_kg, pla_kg, inicio, fin, ok, obs}
│   ├── OP002/event                     ← JSON: {sn, receta_id, inicio, fin, ok, obs}
│   ├── OP004/event                     ← JSON: {sn, t_ext_s, t_int_s, inicio, fin, ok, obs}
│   ├── OP007/event                     ← JSON: {sn, proceso:"VAPORES|INMERSION", receta_id, inicio, fin, ok, obs}
│   ├── OP008/event                     ← JSON: {sn, mat_inyeccion, qty_prep_g, qty_rem_g, inicio, fin, ok, obs}
│   └── OP011/event                     ← JSON: {sn, inicio, fin, ok, obs}
│
├── sistema/
│   ├── alertas                         ← JSON: {origen, nivel:"INFO|WARN|CRIT", msg, ts}
│   ├── heartbeat_watchdog              ← Node-RED publica si ESP lleva >60s sin heartbeat
│   └── consumibles/naoh_estado         ← JSON: {naoh_kg_acum, naoh_kg_max, porcentaje, alerta}
│
└── recetas/
    ├── OP003/activa                    ← JSON receta vigente (retain=true)
    ├── OP005/activa
    ├── OP006/activa
    └── OP009/activa
