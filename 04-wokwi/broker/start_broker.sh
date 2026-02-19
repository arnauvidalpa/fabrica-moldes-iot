#!/bin/bash
# start_broker.sh  –  Arranca Mosquitto para simulación Wokwi
# ─────────────────────────────────────────────────────────────

echo "╔══════════════════════════════════════════════╗"
echo "║  Broker Mosquitto – Fábrica Moldes 3D        ║"
echo "╚══════════════════════════════════════════════╝"

# Detectar IP de la máquina (para que los ESP32 de Wokwi puedan conectar)
IP=$(hostname -I | awk '{print $1}')
echo ""
echo "► Tu IP local: $IP"
echo "► Pon esta IP en cada sketch.ino: #define MQTT_BROKER \"$IP\""
echo "► Puerto MQTT: 1883"
echo ""

# Opción 1: Mosquitto nativo
if command -v mosquitto &> /dev/null; then
    echo "► Iniciando Mosquitto nativo..."
    mosquitto -v -c ./mosquitto.conf
else
    # Opción 2: Docker
    echo "► Mosquitto no encontrado, intentando Docker..."
    if command -v docker &> /dev/null; then
        docker compose up -d
        echo "► Mosquitto iniciado en Docker (puerto 1883)"
        echo "► Ver logs: docker compose logs -f mosquitto"
    else
        echo "✗ Ni Mosquitto ni Docker encontrados."
        echo "  Instala Mosquitto:"
        echo "    Ubuntu/Debian: sudo apt install mosquitto mosquitto-clients"
        echo "    macOS:         brew install mosquitto"
        echo "    Windows:       https://mosquitto.org/download/"
        exit 1
    fi
fi
