# Tacho inteligente (ESP32-S3)

Examen final de Internet de las Cosas - ISEC.
Integrantes: Almirón, Amadio, Francisconi.

## Descripción
Tacho de basura inteligente que mide su nivel de llenado con un sensor ultrasónico, lo muestra en una pantalla OLED y abre la tapa con un servomotor al presionar un pulsador. Si el tacho está lleno o el sensor no mide, bloquea la apertura.

Por WiFi guarda las mediciones y los eventos de la tapa en una base de datos **Supabase**, y una **página web** muestra qué tan lleno está el tacho.

## Componentes
- ESP32-S3 (placa tipo DevKitC con 2 puertos USB-C)
- Pantalla OLED 1.3" SH1106 128x64 (I2C)
- Sensor ultrasónico HC-SR04
- Servo motor SG90
- Pulsador
- 3 resistencias de 1 kΩ (divisor de tensión para el ECHO)
- Protoboard (cortada a 40 filas) y cables dupont
- Cable USB cortado + cargador de 5 V para alimentar el servo
- Recipiente: tacho de plástico con forma de casita

## Conexiones
| Componente | Pin ESP32-S3 |
|---|---|
| OLED SDA | 8 |
| OLED SCL | 9 |
| OLED VCC / GND | 3V3 / GND |
| HC-SR04 TRIG | 4 |
| HC-SR04 ECHO | 5 (a través del divisor de tensión) |
| HC-SR04 VCC / GND | 5Vin / GND |
| Pulsador | 6 y GND (el pin usa `INPUT_PULLUP`) |
| Servo (señal) | 7 |
| Servo (+ / –) | fuente USB aparte / GND común |

**Divisor de tensión del ECHO:** el HC-SR04 devuelve la señal a 5 V y los pines del ESP32 aceptan 3,3 V. ECHO → 1 kΩ → pin 5, y del pin 5 → 2 kΩ (dos de 1 kΩ en serie) → GND. Al pin le llegan 5 V × 2/3 ≈ 3,3 V.

**Alimentación del servo:** el servo toma la corriente de un cable USB cortado conectado a un cargador, no del ESP32. Si se alimenta desde el ESP32, el pico de corriente al moverse hace que la placa se reinicie. Los negativos de todo el circuito están unidos (GND común).

**Placa ESP32-S3:** se usa fuera de la protoboard, conectada con cables macho-hembra. Hubo que puentear con estaño el jumper `IN-OUT` de la placa para que el pin 5Vin entregue 5 V.

## Funcionamiento
Las medidas se configuran al principio del código (`ALTURA_VACIO` y `DISTANCIA_LLENO`). En el prototipo el sensor está en el techo y mide 9,5 cm hasta el fondo con el tacho vacío:
- El porcentaje se calcula entre 9,5 cm (0 %) y 3 cm (100 %).
- Menos de 30 %: "Con espacio". De 30 a 59 %: "Nivel intermedio". De 60 a 89 %: "Casi lleno".
- Desde 90 %: tacho LLENO, la tapa se bloquea.
- Sin lectura del sensor: sin medición, la tapa también se bloquea.
- Cada lectura de distancia es la mediana de 5 mediciones, para descartar rebotes del ultrasonido en las paredes.

**Pulsador:**
- Apretar corto: si hay lugar, el servo abre la tapa (de 10° a 70°, de a 1° para que el movimiento sea suave), espera 5 segundos y la cierra.
- Mantener 2 segundos: **modo vaciado**. La tapa se abre aunque el tacho esté lleno y queda abierta para sacar la bolsa. Se cierra volviendo a apretar.
- Con la tapa cerrada el servo se desactiva, así no zumba ni consume corriente.

## Persistencia de datos (Supabase)
El ESP32 envía los datos por HTTP (API REST de Supabase) a dos tablas:

| Tabla | Columnas | Cuándo se guarda |
|---|---|---|
| `mediciones` | `creado_en`, `distancia_cm`, `nivel_pct`, `estado` | Cada 30 s, o antes si el llenado cambia 5 % o más |
| `eventos` | `creado_en`, `tipo` (`apertura`, `vaciado`, `bloqueo_lleno`, `bloqueo_sin_medicion`), `distancia_cm` | Cada vez que se presiona el pulsador |
| `pantalla` | Una sola fila: `modo` (`normal`, `tapa_abierta`, `vaciado`, `sin_medicion`), `distancia_cm`, `nivel_pct`, `estado`, `actualizado_en` | Apenas cambia lo que muestra la pantalla (mínimo 1 s entre envíos), y cada 10 s aunque no cambie |

La clave usada es pública ("publishable"): las reglas de la base de datos (RLS) solo permiten agregar y leer registros, no modificarlos ni borrarlos. Los scripts de creación están en `supabase/tablas.sql` y `supabase/pantalla.sql`. La tabla `pantalla` también permite actualizar su única fila.

Si no hay WiFi, el tacho sigue funcionando y solo deja de guardar datos. En modo vaciado no se guardan mediciones, porque con la tapa abierta la lectura no es válida.

## Página web
`web/index.html` muestra en grande el estado del tacho y una barra de colores con el espacio ocupado (verde hasta 30 %, amarillo hasta 60 %, rojo desde 60 %; desde 90 % avisa que la tapa está bloqueada). También muestra si la tapa está cerrada, abierta, abierta para vaciar o bloqueada. Se actualiza cada 2 segundos desde la tabla `pantalla`. Con el botón "Ver historial" se ven las últimas mediciones guardadas. Si el tacho no manda datos en 30 segundos, la página avisa que está sin conexión.

## Librerías
U8g2 y ESP32Servo (se instalan desde el gestor de librerías). WiFi, WiFiClientSecure y HTTPClient vienen con el paquete de placas ESP32.

## Configuración de la red
En `sketch.ino`, `WIFI_NOMBRES` y `WIFI_CLAVES` tienen dos redes: primero prueba la de la facultad y, si no se conecta en 10 segundos, prueba el hotspot del celular. Tienen que ser redes de 2,4 GHz.

## Simulación (parcial)
https://wokwi.com/projects/477807075508506625

La simulación de Wokwi corresponde a la versión del parcial (pantalla SSD1306 y red `Wokwi-GUEST`). La versión final está pensada para el prototipo físico.

## Informe
https://docs.google.com/document/d/1ySjKrsOBjqif7KxdQ0PrX85FYjqoNrnKRbl9VoBPTlM/edit?tab=t.0

## Archivos
- `sketch.ino`: código fuente
- `diagram.json`: circuito de Wokwi (versión del parcial)
- `libraries.txt`: librerías de Wokwi
- `web/index.html`: página web de monitoreo
- `supabase/tablas.sql`: tablas `mediciones` y `eventos`, con sus reglas
- `supabase/pantalla.sql`: tabla `pantalla` (estado actual que copia la web)
