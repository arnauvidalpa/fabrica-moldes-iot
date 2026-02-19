#!/bin/bash
# test_mqtt.sh  –  Verifica que el broker funciona y las ESP32 publican
# ─────────────────────────────────────────────────────────────────────

BROKER="${1:-localhost}"
PORT=1883
USER="fabrica"
PASS="fab2026"

echo "Conectando a $BROKER:$PORT..."
echo ""
echo "Escuchando topics fabrica/# (Ctrl+C para salir):"
echo "━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━"

mosquitto_sub \
    -h "$BROKER" -p $PORT \
    -u "$USER" -P "$PASS" \
    -t "fabrica/#" \
    -v \
    --pretty

# Comandos útiles de prueba (ejecutar en otra terminal):
: <<'COMMANDS'
# Enviar START a OP003:
mosquitto_pub -h localhost -u fabrica -P fab2026 \
    -t "fabrica/maquinas/OP003/cmd/start" \
    -m '{"sn":"SN20241201001","pla_kg":0.025,"op":"OP003"}'

# Enviar STOP:
mosquitto_pub -h localhost -u fabrica -P fab2026 \
    -t "fabrica/maquinas/OP003/cmd/stop" -m "STOP"

# Emergencia OP006:
mosquitto_pub -h localhost -u fabrica -P fab2026 \
    -t "fabrica/maquinas/OP006/cmd/emergency" -m "EMERGENCY"

# Cambiar setpoint PID:
mosquitto_pub -h localhost -u fabrica -P fab2026 \
    -t "fabrica/maquinas/OP006/cmd/pid_setpoint" \
    -m '{"sp":70.0}'

# Nueva receta OP005:
mosquitto_pub -h localhost -u fabrica -P fab2026 -r \
    -t "fabrica/recetas/OP005/activa" \
    -m '{"receta_id":"RP-OP005_26","op_codigo":"OP005","ciclos":[{"tipo":"AGUA","t_bombeo_s":60,"bomba_pct":70},{"tipo":"ACIDO_ACETICO","t_bombeo_s":45,"bomba_pct":60}]}'
COMMANDS
