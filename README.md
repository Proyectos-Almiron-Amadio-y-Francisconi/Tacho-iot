# Tacho inteligente (ESP32-S3)

Examen final de Internet de las Cosas - ISEC.
Integrantes: Almirón, Amadio, Francisconi.

## Descripción
Tacho de basura inteligente que mide su nivel de llenado con un sensor ultrasónico, lo muestra en una pantalla OLED y abre la tapa con un servomotor al presionar un pulsador. Si el tacho está lleno o el sensor no mide, bloquea la apertura.

Por WiFi guarda las mediciones y los eventos de la tapa en una base de datos **Supabase**, y una **página web** muestra el estado actual, el historial de llenado y las aperturas.

## Componentes
- ESP32-S3 DevKitC-1
- Pantalla OLED 1.3" SH1106 128x64 (I2C)
- Sensor ultrasónico HC-SR04
- Servo motor SG90
- Pulsador
- Protoboard

## Conexiones
| Componente | Pin ESP32-S3 |
|---|---|
| OLED SDA | 8 |
| OLED SCL | 9 |
| HC-SR04 TRIG | 4 |
| HC-SR04 ECHO | 5 |
| Pulsador | 6 |
| Servo (PWM) | 7 |

## Funcionamiento
Las medidas se configuran al principio del código (`ALTURA_VACIO` y `DISTANCIA_LLENO`). Para el prototipo (tacho de plástico de 24 x 27 x 36 cm):
- Menos de 8 cm: tacho LLENO (100 %), la tapa se bloquea.
- Entre 8 y 32 cm: nivel intermedio, con porcentaje.
- Más de 32 cm: hay espacio.
- Sin lectura del sensor: sin medición, la tapa también se bloquea.
- Al presionar el pulsador, el servo abre la tapa (90°), espera 3 segundos y la cierra (0°).

## Persistencia de datos (Supabase)
El ESP32 envía los datos por HTTP (API REST de Supabase) a dos tablas:

| Tabla | Columnas | Cuándo se guarda |
|---|---|---|
| `mediciones` | `creado_en`, `distancia_cm`, `nivel_pct`, `estado` | Cada 30 s, o antes si el llenado cambia 5 % o más |
| `eventos` | `creado_en`, `tipo` (`apertura`, `bloqueo_lleno`, `bloqueo_sin_medicion`), `distancia_cm` | Cada vez que se presiona el pulsador |

La clave usada es pública ("publishable"): las reglas de la base de datos (RLS) solo permiten agregar y leer registros, no modificarlos ni borrarlos. El script de creación está en `supabase/tablas.sql`.

Si no hay WiFi, el tacho sigue funcionando y solo deja de guardar datos.

## Página web
`web/index.html` lee la base de datos cada 5 segundos y muestra el nivel actual, un gráfico del historial, la cantidad de aperturas y bloqueos de las últimas 24 horas y los últimos eventos de la tapa.

## Librerías
U8g2 y ESP32Servo (se instalan desde el gestor de librerías). WiFi, WiFiClientSecure y HTTPClient vienen con el paquete de placas ESP32.

## Configuración para el prototipo físico
En `sketch.ino`, cambiar `WIFI_NOMBRE` y `WIFI_CLAVE` por los datos de la red. En Wokwi se usa la red `Wokwi-GUEST` y una pantalla SSD1306 (ver comentario en el código).

## Simulación
https://wokwi.com/projects/477807075508506625

## Informe
https://docs.google.com/document/d/1ySjKrsOBjqif7KxdQ0PrX85FYjqoNrnKRbl9VoBPTlM/edit?tab=t.0

## Archivos
- `sketch.ino`: código fuente
- `diagram.json`: circuito de Wokwi
- `libraries.txt`: librerías de Wokwi
- `web/index.html`: página web de monitoreo
- `supabase/tablas.sql`: creación de las tablas y reglas de la base de datos
