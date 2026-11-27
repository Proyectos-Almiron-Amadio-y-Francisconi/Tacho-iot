/*
  ==========================================================================
  TACHO DE BASURA INTELIGENTE - ESP32-S3
  Examen final de Internet de las Cosas - ISEC
  Integrantes: Almirón, Amadio, Francisconi
  ==========================================================================

  Qué hace el programa:
  1. Mide la distancia hasta los residuos con el sensor ultrasónico HC-SR04
     y calcula el porcentaje de llenado del tacho.
  2. Muestra el estado en la pantalla OLED (distancia, porcentaje y una
     barra de llenado).
  3. Al presionar el pulsador abre la tapa con el servomotor y la cierra a
     los 3 segundos. Si el tacho está lleno o el sensor no mide, la apertura
     se bloquea.
  4. Se conecta por WiFi y guarda los datos en una base de datos Supabase:
       - tabla "mediciones": distancia, porcentaje y estado del tacho.
       - tabla "eventos": cada apertura y cada bloqueo de la tapa.
     Una página web lee esa base de datos y muestra la información.

  Si no hay WiFi, el tacho sigue funcionando igual (mide, muestra y abre la
  tapa); solo deja de guardar los datos hasta que se recupere la conexión.
*/

// ==========================================================================
// 1. LIBRERÍAS
// ==========================================================================
#include <Arduino.h>           // Funciones básicas de Arduino para el ESP32
#include <Wire.h>              // Comunicación I2C (la usa la pantalla OLED)
#include <U8g2lib.h>           // Control de la pantalla OLED (texto y dibujos)
#include <ESP32Servo.h>        // Control del servomotor con PWM en el ESP32
#include <WiFi.h>              // Conexión a la red WiFi
#include <WiFiClientSecure.h>  // Conexión segura HTTPS
#include <HTTPClient.h>        // Envío de peticiones HTTP a la API de Supabase

// ==========================================================================
// 2. CONFIGURACIÓN DE WIFI Y BASE DE DATOS
// ==========================================================================
// Red WiFi. "Wokwi-GUEST" es la red del simulador Wokwi (no lleva clave).
// Para el prototipo físico, reemplazar por el nombre y la clave de la red.
const char* WIFI_NOMBRE = "Wokwi-GUEST";
const char* WIFI_CLAVE = "";

// Datos del proyecto en Supabase.
// La clave "publishable" es pública: la base de datos solo permite a esta
// clave AGREGAR y LEER registros, nunca modificarlos ni borrarlos.
const char* SUPABASE_URL = "https://eziixrgiylgtlogvzwei.supabase.co";
const char* SUPABASE_CLAVE = "sb_publishable_maR2-F0iGmQSIB7WFvdx3Q_tGbgD7fa";

// Cada cuánto se guarda una medición aunque el nivel no cambie (milisegundos).
const unsigned long INTERVALO_ENVIO = 30000;  // 30 segundos

// Cambio mínimo de llenado (en %) para guardar una medición antes de tiempo.
const int CAMBIO_MINIMO_NIVEL = 5;

// ==========================================================================
// 3. PANTALLA OLED SH1106 128x64 (I2C)
// ==========================================================================
// La pantalla del prototipo es de 1.3" con controlador SH1106.
// En el simulador Wokwi se usa una SSD1306: para simular, cambiar la línea
// por U8G2_SSD1306_128X64_NONAME_F_HW_I2C.
U8G2_SH1106_128X64_NONAME_F_HW_I2C u8g2(
  U8G2_R0,       // Sin rotación
  U8X8_PIN_NONE  // La pantalla no usa pin de reset
);

// ==========================================================================
// 4. PINES DEL ESP32-S3
// ==========================================================================
const int TRIG_PIN = 4;    // Sensor HC-SR04: emite el pulso ultrasónico
const int ECHO_PIN = 5;    // Sensor HC-SR04: recibe el eco
const int BUTTON_PIN = 6;  // Pulsador para pedir la apertura de la tapa
const int SERVO_PIN = 7;   // Señal PWM del servomotor
const int SDA_PIN = 8;     // Datos I2C de la pantalla
const int SCL_PIN = 9;     // Reloj I2C de la pantalla

// ==========================================================================
// 5. MEDIDAS DEL TACHO
// ==========================================================================
// Distancias en centímetros, medidas desde el sensor (pegado abajo de la
// tapa) hacia el fondo. Ajustar si se cambia de tacho.
// Prototipo: tacho de plástico de 24 x 27 x 36 cm.
const float ALTURA_VACIO = 32.0;    // Distancia al fondo con el tacho vacío
const float DISTANCIA_LLENO = 8.0;  // Por debajo de esto, el tacho está lleno

// ==========================================================================
// 6. CONFIGURACIÓN DEL SERVO
// ==========================================================================
Servo servoTapa;

const int TAPA_CERRADA = 0;    // Ángulo del servo con la tapa cerrada
const int TAPA_ABIERTA = 90;   // Ángulo del servo con la tapa abierta
const unsigned long TIEMPO_TAPA_ABIERTA = 3000;  // 3 segundos abierta

// ==========================================================================
// 7. VARIABLES DEL TACHO
// ==========================================================================
float distancia = -1;    // Última distancia medida (-1 = sin medición)
int nivelLlenado = 0;    // Porcentaje de llenado (0 a 100)

String estadoTacho = "";  // Texto del estado: "Con espacio", "LLENO", etc.
String colorEstado = "";  // Color asociado al estado (para la interfaz)

bool aperturaPermitida = false;  // Si la última pulsación pudo abrir la tapa
bool tapaAbierta = false;        // Si la tapa está abierta en este momento

// Variables para decidir cuándo guardar una medición
unsigned long ultimoEnvio = 0;  // Momento del último envío (millis)
int ultimoNivelEnviado = -1;    // Porcentaje enviado la última vez

// ==========================================================================
// 8. FUNCIONES PERSONALIZADAS
// ==========================================================================

// --------------------------------------------------------------------------
// conectarWiFi(): intenta conectarse a la red durante 10 segundos como
// máximo. Si no lo logra, el programa sigue sin conexión.
// --------------------------------------------------------------------------
void conectarWiFi() {
  Serial.print("Conectando a WiFi");
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_NOMBRE, WIFI_CLAVE);

  unsigned long inicio = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - inicio < 10000) {
    delay(500);
    Serial.print(".");
  }

  if (WiFi.status() == WL_CONNECTED) {
    Serial.print("\nWiFi conectado. IP: ");
    Serial.println(WiFi.localIP());
  } else {
    Serial.println("\nSin WiFi: el tacho funciona sin guardar datos.");
  }
}

// --------------------------------------------------------------------------
// enviarASupabase(): guarda un registro en una tabla de la base de datos.
// Usa la API REST de Supabase: una petición HTTP POST con los datos en
// formato JSON. Devuelve true si se guardó bien.
// --------------------------------------------------------------------------
bool enviarASupabase(const char* tabla, const String& json) {
  // Sin conexión no se puede enviar; se intenta reconectar en segundo plano
  if (WiFi.status() != WL_CONNECTED) {
    WiFi.reconnect();
    return false;
  }

  WiFiClientSecure cliente;
  cliente.setInsecure();  // No valida el certificado (simplifica el prototipo)

  HTTPClient http;
  String url = String(SUPABASE_URL) + "/rest/v1/" + tabla;
  http.begin(cliente, url);
  http.setTimeout(5000);

  // Encabezados que pide Supabase: la clave y el tipo de dato enviado
  http.addHeader("apikey", SUPABASE_CLAVE);
  http.addHeader("Content-Type", "application/json");
  http.addHeader("Prefer", "return=minimal");  // No devolver el registro

  int codigo = http.POST(json);
  http.end();

  // 201 = registro creado correctamente
  if (codigo == 201) {
    Serial.print("Guardado en ");
    Serial.println(tabla);
    return true;
  }

  Serial.print("Error al guardar en ");
  Serial.print(tabla);
  Serial.print(". Código HTTP: ");
  Serial.println(codigo);
  return false;
}

// --------------------------------------------------------------------------
// guardarMedicion(): arma el JSON con la medición actual y lo envía a la
// tabla "mediciones".
// --------------------------------------------------------------------------
void guardarMedicion() {
  String json = "{\"distancia_cm\":" + String(distancia, 1) +
                ",\"nivel_pct\":" + String(nivelLlenado) +
                ",\"estado\":\"" + estadoTacho + "\"}";

  if (enviarASupabase("mediciones", json)) {
    ultimoNivelEnviado = nivelLlenado;
  }
  // Aunque falle, se reinicia el contador para no reintentar en cada ciclo
  ultimoEnvio = millis();
}

// --------------------------------------------------------------------------
// guardarEvento(): registra en la tabla "eventos" una apertura de la tapa
// o un bloqueo (tacho lleno o sensor sin medición).
// --------------------------------------------------------------------------
void guardarEvento(const char* tipo) {
  String json = "{\"tipo\":\"" + String(tipo) + "\"";

  if (distancia >= 0) {
    json += ",\"distancia_cm\":" + String(distancia, 1);
  }
  json += "}";

  enviarASupabase("eventos", json);
}

// --------------------------------------------------------------------------
// medirDistancia(): dispara el sensor HC-SR04 y calcula la distancia en cm.
// El sensor emite un pulso de ultrasonido y mide cuánto tarda en volver el
// eco. Distancia = tiempo x velocidad del sonido (0,0343 cm/µs) / 2
// (se divide por 2 porque el sonido va y vuelve).
// Devuelve -1 si no recibe eco.
// --------------------------------------------------------------------------
float medirDistancia() {
  // Pulso de 10 µs en TRIG para iniciar la medición
  digitalWrite(TRIG_PIN, LOW);
  delayMicroseconds(2);
  digitalWrite(TRIG_PIN, HIGH);
  delayMicroseconds(10);
  digitalWrite(TRIG_PIN, LOW);

  // Tiempo en µs que el pin ECHO queda en alto (máximo 30 ms de espera)
  long duracion = pulseIn(ECHO_PIN, HIGH, 30000);

  if (duracion == 0) {
    return -1;  // No volvió el eco: medición inválida
  }

  return duracion * 0.0343 / 2.0;
}

// --------------------------------------------------------------------------
// actualizarEstado(): a partir de la distancia calcula el porcentaje de
// llenado y el estado del tacho.
//   - Sin medición:            "Sin medicion"
//   - Menos de DISTANCIA_LLENO: "LLENO" (100 %)
//   - Hasta ALTURA_VACIO:       "Nivel intermedio" (porcentaje proporcional)
//   - Más que ALTURA_VACIO:     "Con espacio" (0 %)
// --------------------------------------------------------------------------
void actualizarEstado() {
  if (distancia < 0) {
    estadoTacho = "Sin medicion";
    colorEstado = "GRIS";
    nivelLlenado = 0;
  }
  else if (distancia < DISTANCIA_LLENO) {
    estadoTacho = "LLENO";
    colorEstado = "ROJO";
    nivelLlenado = 100;
  }
  else if (distancia <= ALTURA_VACIO) {
    estadoTacho = "Nivel intermedio";
    colorEstado = "AMARILLO";

    // Regla de tres: cuánto del espacio útil está ocupado
    nivelLlenado = (int)(
      (ALTURA_VACIO - distancia) / (ALTURA_VACIO - DISTANCIA_LLENO) * 100.0
    );
    nivelLlenado = constrain(nivelLlenado, 0, 100);
  }
  else {
    estadoTacho = "Con espacio";
    colorEstado = "VERDE";
    nivelLlenado = 0;
  }
}

// --------------------------------------------------------------------------
// mostrarPantalla(): dibuja en la OLED el título, la distancia, el
// porcentaje, una barra de llenado y un mensaje según el estado.
// --------------------------------------------------------------------------
void mostrarPantalla() {
  u8g2.clearBuffer();

  // Título y línea separadora
  u8g2.setFont(u8g2_font_6x12_tf);
  u8g2.drawStr(0, 10, "TACHO INTELIGENTE");
  u8g2.drawHLine(0, 13, 128);

  // Indicador de WiFi en la esquina superior derecha
  if (WiFi.status() == WL_CONNECTED) {
    u8g2.drawStr(110, 10, "W");
  }

  // Si el sensor no mide, se avisa y no se dibuja el resto
  if (distancia < 0) {
    u8g2.drawStr(0, 28, "Sin medicion valida");
    u8g2.drawStr(0, 43, "Revisar sensor");
    u8g2.sendBuffer();
    return;
  }

  // Distancia medida
  char textoDistancia[24];
  snprintf(textoDistancia, sizeof(textoDistancia),
           "Distancia: %.1f cm", distancia);
  u8g2.drawStr(0, 25, textoDistancia);

  // Porcentaje de llenado
  char textoNivel[24];
  snprintf(textoNivel, sizeof(textoNivel),
           "Capacidad: %d%%", nivelLlenado);
  u8g2.drawStr(0, 38, textoNivel);

  // Barra de llenado: un marco y un relleno proporcional al porcentaje
  const int barraX = 3;
  const int barraY = 42;
  const int barraAncho = 122;
  const int barraAlto = 12;

  u8g2.drawFrame(barraX, barraY, barraAncho, barraAlto);

  int anchoRelleno = (barraAncho - 4) * nivelLlenado / 100;
  if (anchoRelleno > 0) {
    u8g2.drawBox(barraX + 2, barraY + 2, anchoRelleno, barraAlto - 4);
  }

  // Mensaje inferior según el estado
  if (distancia < DISTANCIA_LLENO) {
    u8g2.drawStr(0, 63, "LLENO! VACIAR TACHO");
  }
  else if (tapaAbierta) {
    u8g2.drawStr(0, 63, "Tapa abierta");
  }
  else if (distancia <= ALTURA_VACIO) {
    u8g2.drawStr(0, 63, "Nivel intermedio");
  }
  else {
    u8g2.drawStr(0, 63, "Hay espacio disponible");
  }

  u8g2.sendBuffer();
}

// --------------------------------------------------------------------------
// controlarTapa(): revisa el pulsador. Si se presionó:
//   - Tacho lleno o sin medición: bloquea la apertura y registra el evento.
//   - Si hay espacio: abre la tapa, espera 3 segundos, la cierra y registra
//     la apertura.
// --------------------------------------------------------------------------
void controlarTapa() {
  // El pulsador usa resistencia pull-up interna: presionado = LOW
  if (digitalRead(BUTTON_PIN) != LOW) {
    return;
  }

  // Antirrebote: esperar y confirmar que sigue presionado
  delay(30);
  if (digitalRead(BUTTON_PIN) != LOW) {
    return;
  }

  // Bloquear si el tacho está lleno o el sensor no mide
  if (distancia < 0 || distancia < DISTANCIA_LLENO) {
    aperturaPermitida = false;

    if (distancia >= 0) {
      Serial.println("TACHO LLENO: vaciar antes de abrir.");
      guardarEvento("bloqueo_lleno");
    } else {
      Serial.println("Sin medicion valida. Tapa bloqueada.");
      guardarEvento("bloqueo_sin_medicion");
    }
  }
  else {
    aperturaPermitida = true;

    // Abrir la tapa
    Serial.println("Abriendo tapa...");
    tapaAbierta = true;
    servoTapa.write(TAPA_ABIERTA);
    mostrarPantalla();

    // Registrar la apertura mientras la tapa está abierta
    unsigned long inicio = millis();
    guardarEvento("apertura");

    // Mantener abierta hasta completar el tiempo configurado
    while (millis() - inicio < TIEMPO_TAPA_ABIERTA) {
      delay(10);
    }

    // Cerrar la tapa
    Serial.println("Cerrando tapa...");
    servoTapa.write(TAPA_CERRADA);
    tapaAbierta = false;
    delay(500);  // Dar tiempo a que la tapa termine de bajar antes de medir
    mostrarPantalla();
  }

  // Esperar a que se suelte el pulsador para no repetir la acción
  while (digitalRead(BUTTON_PIN) == LOW) {
    delay(10);
  }
  delay(30);
}

// ==========================================================================
// 9. SETUP: CONFIGURACIÓN INICIAL (se ejecuta una sola vez al encender)
// ==========================================================================
void setup() {
  // Monitor serie para ver mensajes en la computadora
  Serial.begin(115200);

  // Pines del sensor y del pulsador
  pinMode(TRIG_PIN, OUTPUT);
  pinMode(ECHO_PIN, INPUT);
  pinMode(BUTTON_PIN, INPUT_PULLUP);

  // Servo: frecuencia de 50 Hz y pulsos de 500 a 2400 µs; arranca cerrado
  servoTapa.setPeriodHertz(50);
  servoTapa.attach(SERVO_PIN, 500, 2400);
  servoTapa.write(TAPA_CERRADA);

  // Pantalla OLED por I2C en los pines 8 (SDA) y 9 (SCL)
  Wire.begin(SDA_PIN, SCL_PIN);
  u8g2.begin();

  u8g2.clearBuffer();
  u8g2.setFont(u8g2_font_6x12_tf);
  u8g2.drawStr(10, 28, "Iniciando tacho...");
  u8g2.drawStr(10, 43, "Conectando WiFi");
  u8g2.sendBuffer();

  // Conexión WiFi (si falla, el tacho funciona igual sin guardar datos)
  conectarWiFi();
}

// ==========================================================================
// 10. LOOP: BUCLE PRINCIPAL (se repite mientras el ESP32 esté encendido)
// ==========================================================================
void loop() {
  // 1) Medir y calcular el estado del tacho
  distancia = medirDistancia();
  actualizarEstado();

  // 2) Atender el pulsador (abrir o bloquear la tapa)
  controlarTapa();

  // 3) Actualizar la pantalla
  mostrarPantalla();

  // 4) Guardar la medición si pasó el intervalo o si el nivel cambió bastante
  //    (con al menos 3 segundos entre envíos para no saturar la red)
  unsigned long tiempoDesdeEnvio = millis() - ultimoEnvio;
  bool pasoElIntervalo = tiempoDesdeEnvio >= INTERVALO_ENVIO;
  bool cambioElNivel = ultimoNivelEnviado < 0 ||
                       abs(nivelLlenado - ultimoNivelEnviado) >= CAMBIO_MINIMO_NIVEL;

  if (distancia >= 0 && (pasoElIntervalo || (cambioElNivel && tiempoDesdeEnvio >= 3000))) {
    guardarMedicion();
  }

  // 5) Mostrar los datos en el monitor serie
  Serial.print("Distancia: ");
  Serial.print(distancia);
  Serial.print(" cm | Estado: ");
  Serial.print(estadoTacho);
  Serial.print(" | Capacidad: ");
  Serial.print(nivelLlenado);
  Serial.println("%");

  delay(100);
}
