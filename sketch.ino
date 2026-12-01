// Tacho de basura inteligente - ESP32-S3
// Internet de las Cosas - ISEC
// Almirón, Amadio, Francisconi
//
// Mide el nivel de llenado con un sensor ultrasonico, lo muestra en una
// pantalla OLED y abre la tapa con un servo al apretar el boton.
// Si el tacho esta lleno bloquea la tapa. Por WiFi guarda las mediciones
// y los eventos en Supabase, y una pagina web los muestra.

// ---------- LIBRERIAS ----------
#include <Arduino.h>
#include <Wire.h>              // comunicacion I2C con la pantalla
#include <U8g2lib.h>           // dibujar texto y graficos en la pantalla OLED
#include <ESP32Servo.h>        // manejar el servo con la señal PWM del ESP32
#include <WiFi.h>              // conectarse a la red WiFi
#include <WiFiClientSecure.h>  // conexion HTTPS (Supabase usa https)
#include <HTTPClient.h>        // mandar los datos con pedidos HTTP POST

// ---------- CONFIGURACION DE RED Y BASE DE DATOS ----------
// WiFi: primero prueba la red de la facultad y, si no conecta, el celular
const char* WIFI_NOMBRES[] = {"ISEC WF", "AMADIO_WIFI"};
const char* WIFI_CLAVES[] = {"isec2020", "12345678"};
const int CANTIDAD_REDES = 2;

// Supabase: direccion del proyecto y clave publica (solo permite agregar y leer)
const char* SUPABASE_URL = "https://eziixrgiylgtlogvzwei.supabase.co";
const char* SUPABASE_CLAVE = "sb_publishable_maR2-F0iGmQSIB7WFvdx3Q_tGbgD7fa";

const unsigned long INTERVALO_ENVIO = 30000;  // guarda cada 30 seg
const int CAMBIO_MINIMO_NIVEL = 5;            // o si el nivel cambia 5%
const unsigned long INTERVALO_PANTALLA = 15000;  // la web recibe la pantalla cada 15 seg, o al momento si cambia

// ---------- COMPONENTES Y PINES ----------
// Pantalla OLED 1.3" (driver SH1106) por I2C
U8G2_SH1106_128X64_NONAME_F_HW_I2C u8g2(U8G2_R0, U8X8_PIN_NONE);

// Pines
const int TRIG_PIN = 4;
const int ECHO_PIN = 5;
const int BUTTON_PIN = 6;
const int SERVO_PIN = 7;
const int SDA_PIN = 8;
const int SCL_PIN = 9;

// Medidas del tacho en cm (casita, sensor en el techo)
const float ALTURA_VACIO = 9.5;
const float DISTANCIA_LLENO = 3.0;  // a esta distancia el tacho esta al 100%

// Servo
Servo servoTapa;
const int TAPA_CERRADA = 10;   // no 0, para que no empuje contra su tope
const int TAPA_ABIERTA = 65;
const unsigned long TIEMPO_TAPA_ABIERTA = 5000;
int anguloServo = TAPA_CERRADA;
const unsigned long TIEMPO_PULSACION_LARGA = 2000;  // mantener 2 seg = modo vaciado

// ---------- VARIABLES DE ESTADO ----------
// guardan como esta el tacho en cada momento
float distancia = -1;      // en cm, -1 = el sensor no midio
int nivelLlenado = 0;      // porcentaje de 0 a 100
String estadoTacho = "";
bool tapaAbierta = false;
bool modoVaciado = false;  // tapa abierta para sacar la bolsa

// ---------- BOTON (INTERRUPCION) ----------
// el boton se detecta con una interrupcion: aunque el ESP32 este ocupado
// mandando datos por WiFi, la apretada queda anotada y no se pierde
volatile bool botonApretado = false;
volatile unsigned long momentoApretado = 0;

void IRAM_ATTR alApretarBoton() {
  if (!botonApretado) {
    botonApretado = true;
    momentoApretado = millis();
  }
}

// control de cuando se guarda una medicion en el historial
unsigned long ultimoEnvio = 0;
int ultimoNivelEnviado = -1;

// lo ultimo que se mando de la pantalla a la web
unsigned long ultimoEnvioPantalla = 0;
String ultimoModoPantalla = "";
String ultimoEstadoPantalla = "";
int ultimoNivelPantalla = -1;

// ---------- FUNCIONES DE RED ----------

// prueba cada red durante 10 seg; si ninguna conecta, el tacho sigue andando sin WiFi
void conectarWiFi() {
  WiFi.mode(WIFI_STA);

  for (int i = 0; i < CANTIDAD_REDES; i++) {
    Serial.print("Conectando a ");
    Serial.print(WIFI_NOMBRES[i]);
    WiFi.begin(WIFI_NOMBRES[i], WIFI_CLAVES[i]);

    // espera 10 seg como maximo por cada red
    unsigned long inicio = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - inicio < 10000) {
      delay(500);
      Serial.print(".");
    }

    if (WiFi.status() == WL_CONNECTED) {
      Serial.print("\nConectado. IP: ");
      Serial.println(WiFi.localIP());
      return;
    }

    Serial.println("\nNo conecto, pruebo la siguiente");
    WiFi.disconnect();
  }

  Serial.println("No se pudo conectar a ninguna red, sigue sin WiFi");
}

// manda un registro (en formato JSON) a una tabla de Supabase por HTTP POST.
// devuelve true si se guardo (respuesta 2xx)
bool enviarASupabase(const char* tabla, const String& json) {
  if (WiFi.status() != WL_CONNECTED) {
    WiFi.reconnect();
    return false;
  }

  WiFiClientSecure cliente;
  cliente.setInsecure();

  String url = String(SUPABASE_URL) + "/rest/v1/" + tabla;
  if (strcmp(tabla, "pantalla") == 0) {
    url += "?on_conflict=id";  // si la fila ya existe, la pisa
  }

  HTTPClient http;
  http.begin(cliente, url);
  http.setTimeout(3000);
  http.addHeader("apikey", SUPABASE_CLAVE);
  http.addHeader("Content-Type", "application/json");
  http.addHeader("Prefer", "resolution=merge-duplicates,return=minimal");

  int codigo = http.POST(json);
  http.end();

  if (codigo >= 200 && codigo < 300) {
    Serial.print("Guardado en ");
    Serial.println(tabla);
    return true;
  }

  Serial.print("Error al guardar en ");
  Serial.print(tabla);
  Serial.print(": ");
  Serial.println(codigo);
  return false;
}

// guarda distancia, nivel y estado en la tabla mediciones (historial)
void guardarMedicion() {
  String json = "{\"distancia_cm\":" + String(distancia, 1) +
                ",\"nivel_pct\":" + String(nivelLlenado) +
                ",\"estado\":\"" + estadoTacho + "\"}";

  if (enviarASupabase("mediciones", json)) {
    ultimoNivelEnviado = nivelLlenado;
  }
  ultimoEnvio = millis();
}

// tipo: apertura, vaciado, bloqueo_lleno o bloqueo_sin_medicion
void guardarEvento(const char* tipo) {
  String json = "{\"tipo\":\"" + String(tipo) + "\"";
  if (distancia >= 0) {
    json += ",\"distancia_cm\":" + String(distancia, 1);
  }
  json += "}";

  enviarASupabase("eventos", json);
}

// que esta mostrando la pantalla en este momento
String modoPantalla() {
  if (modoVaciado) return "vaciado";
  if (distancia < 0) return "sin_medicion";
  if (tapaAbierta) return "tapa_abierta";
  return "normal";
}

// pisa la unica fila de la tabla pantalla, asi la web muestra lo mismo que el tacho
void enviarPantalla() {
  String modo = modoPantalla();
  String json = "{\"id\":1,\"modo\":\"" + modo + "\"";
  if (distancia >= 0) {
    json += ",\"distancia_cm\":" + String(distancia, 1) +
            ",\"nivel_pct\":" + String(nivelLlenado) +
            ",\"estado\":\"" + estadoTacho + "\"";
  } else {
    json += ",\"distancia_cm\":null,\"nivel_pct\":null,\"estado\":null";
  }
  json += "}";

  enviarASupabase("pantalla", json);
  ultimoEnvioPantalla = millis();
  ultimoModoPantalla = modo;
  ultimoEstadoPantalla = estadoTacho;
  ultimoNivelPantalla = nivelLlenado;
}

// ---------- SENSOR ULTRASONICO ----------

// manda un pulso de 10 microsegundos por TRIG y mide cuanto tarda el eco en ECHO
float medirUnaVez() {
  digitalWrite(TRIG_PIN, LOW);
  delayMicroseconds(2);
  digitalWrite(TRIG_PIN, HIGH);
  delayMicroseconds(10);
  digitalWrite(TRIG_PIN, LOW);

  long duracion = pulseIn(ECHO_PIN, HIGH, 30000);
  if (duracion == 0) {
    return -1;  // no hubo eco
  }

  // velocidad del sonido 0.0343 cm/us, dividido 2 porque va y vuelve
  return duracion * 0.0343 / 2.0;
}

// Mide 5 veces y se queda con la del medio, asi un rebote suelto no cambia el nivel
float medirDistancia() {
  float lecturas[5];
  int cantidad = 0;

  for (int i = 0; i < 5; i++) {
    float d = medirUnaVez();
    if (d > 0) {
      lecturas[cantidad] = d;
      cantidad++;
    }
    delay(30);
  }

  if (cantidad == 0) {
    return -1;
  }

  // ordeno de menor a mayor
  for (int i = 0; i < cantidad - 1; i++) {
    for (int j = i + 1; j < cantidad; j++) {
      if (lecturas[j] < lecturas[i]) {
        float aux = lecturas[i];
        lecturas[i] = lecturas[j];
        lecturas[j] = aux;
      }
    }
  }

  return lecturas[cantidad / 2];
}

// ---------- ESTADO DEL TACHO ----------
// 0-29% con espacio, 30-59% intermedio, 60-89% casi lleno, 90% o mas lleno
void actualizarEstado() {
  if (distancia < 0) {
    estadoTacho = "Sin medicion";
    nivelLlenado = 0;
    return;
  }

  // regla de tres entre vacio (0%) y lleno (100%)
  nivelLlenado = (ALTURA_VACIO - distancia) / (ALTURA_VACIO - DISTANCIA_LLENO) * 100;
  nivelLlenado = constrain(nivelLlenado, 0, 100);

  if (nivelLlenado >= 90) {
    estadoTacho = "LLENO";
  } else if (nivelLlenado >= 60) {
    estadoTacho = "Casi lleno";
  } else if (nivelLlenado >= 30) {
    estadoTacho = "Nivel intermedio";
  } else {
    estadoTacho = "Con espacio";
  }
}

// ---------- PANTALLA OLED ----------
// dibuja la pantalla segun el estado: modo vaciado, sin medicion o normal
void mostrarPantalla() {
  u8g2.clearBuffer();
  u8g2.setFont(u8g2_font_6x12_tf);
  u8g2.drawStr(0, 10, "TACHO INTELIGENTE");
  u8g2.drawHLine(0, 13, 128);

  if (WiFi.status() == WL_CONNECTED) {
    u8g2.drawStr(110, 10, "W");
  }

  if (modoVaciado && distancia < 0) {
    u8g2.drawStr(0, 28, "MODO VACIADO");
    u8g2.drawStr(0, 43, "Sacar la bolsa");
    u8g2.drawStr(0, 58, "Apretar para cerrar");
    u8g2.sendBuffer();
    return;
  }

  if (distancia < 0) {
    u8g2.drawStr(0, 28, "Sin medicion valida");
    u8g2.drawStr(0, 43, "Revisar sensor");
    u8g2.sendBuffer();
    return;
  }

  char texto[24];
  if (modoVaciado) {
    u8g2.drawStr(0, 25, "MODO VACIADO");
  } else {
    snprintf(texto, sizeof(texto), "Distancia: %.1f cm", distancia);
    u8g2.drawStr(0, 25, texto);
  }

  snprintf(texto, sizeof(texto), "Capacidad: %d%%", nivelLlenado);
  u8g2.drawStr(0, 38, texto);

  // barra de llenado
  u8g2.drawFrame(3, 42, 122, 12);
  int relleno = 118 * nivelLlenado / 100;
  if (relleno > 0) {
    u8g2.drawBox(5, 44, relleno, 8);
  }

  if (modoVaciado) {
    u8g2.drawStr(0, 63, "Apretar para cerrar");
  } else if (estadoTacho == "LLENO") {
    u8g2.drawStr(0, 63, "LLENO! VACIAR TACHO");
  } else if (tapaAbierta) {
    u8g2.drawStr(0, 63, "Tapa abierta");
  } else if (estadoTacho == "Casi lleno") {
    u8g2.drawStr(0, 63, "Casi lleno");
  } else if (estadoTacho == "Nivel intermedio") {
    u8g2.drawStr(0, 63, "Nivel intermedio");
  } else {
    u8g2.drawStr(0, 63, "Hay espacio disponible");
  }

  u8g2.sendBuffer();
}

// ---------- SERVO Y TAPA ----------

// con la tapa cerrada el servo se apaga: no zumba ni gasta corriente.
// deja el pin de la señal en 0 para que el servo no agarre ruido
void apagarServo() {
  servoTapa.detach();
  pinMode(SERVO_PIN, OUTPUT);
  digitalWrite(SERVO_PIN, LOW);
}

// mueve el servo de a 1 grado para que la tapa se mueva suave
// y no pida mucha corriente de golpe
void moverServo(int destino) {
  if (!servoTapa.attached()) {
    servoTapa.attach(SERVO_PIN, 500, 2400);
    servoTapa.write(anguloServo);
  }

  int paso = (destino > anguloServo) ? 1 : -1;
  while (anguloServo != destino) {
    anguloServo += paso;
    servoTapa.write(anguloServo);
    delay(10);
  }

  if (destino == TAPA_CERRADA) {
    delay(300);
    apagarServo();
  }
}

// espera a que suelten el boton y recien ahi acepta otra apretada
void esperarQueSuelte() {
  while (digitalRead(BUTTON_PIN) == LOW) {
    delay(10);
  }
  delay(50);               // espera que deje de rebotar
  botonApretado = false;   // recien ahi acepta otra apretada
}

// apretar corto: abre 5 seg si hay lugar
// mantener 2 seg: modo vaciado, abre aunque este lleno y queda abierta
void controlarTapa() {
  if (!botonApretado) return;

  // si esta en modo vaciado, apretar cierra la tapa
  if (modoVaciado) {
    Serial.println("Fin del vaciado, cerrando tapa");
    moverServo(TAPA_CERRADA);
    modoVaciado = false;
    tapaAbierta = false;
    esperarQueSuelte();
    delay(500);
    return;
  }

  // ver cuanto tiempo lo mantiene apretado, contando desde que lo apreto.
  // con INPUT_PULLUP, apretado = LOW. Solo lo cuenta como suelto si queda
  // 100 ms sin apretar, asi el rebote del boton no corta la cuenta
  int msSuelto = 0;
  while (millis() - momentoApretado < TIEMPO_PULSACION_LARGA && msSuelto < 100) {
    if (digitalRead(BUTTON_PIN) == HIGH) {
      msSuelto += 10;
    } else {
      msSuelto = 0;
    }
    delay(10);
  }

  // si llego a los 2 seg y lo sigue apretando, es pulsacion larga
  if (msSuelto < 100 && digitalRead(BUTTON_PIN) == LOW) {
    Serial.println("Modo vaciado, abriendo tapa");
    modoVaciado = true;
    tapaAbierta = true;
    moverServo(TAPA_ABIERTA);
    mostrarPantalla();
    enviarPantalla();
    guardarEvento("vaciado");
    esperarQueSuelte();
    return;
  }

  if (distancia < 0) {
    Serial.println("Sin medicion, tapa bloqueada");
    guardarEvento("bloqueo_sin_medicion");
  }
  else if (estadoTacho == "LLENO") {
    Serial.println("Tacho lleno, tapa bloqueada");
    guardarEvento("bloqueo_lleno");
  }
  else {
    Serial.println("Abriendo tapa");
    tapaAbierta = true;
    moverServo(TAPA_ABIERTA);
    mostrarPantalla();

    unsigned long inicio = millis();
    enviarPantalla();
    guardarEvento("apertura");
    while (millis() - inicio < TIEMPO_TAPA_ABIERTA) {
      delay(10);
    }

    Serial.println("Cerrando tapa");
    moverServo(TAPA_CERRADA);
    tapaAbierta = false;
    delay(500);  // que termine de bajar antes de medir
    mostrarPantalla();
  }

  esperarQueSuelte();
}

// ---------- SETUP: se ejecuta una vez al prender ----------
void setup() {
  Serial.begin(115200);

  pinMode(TRIG_PIN, OUTPUT);
  pinMode(ECHO_PIN, INPUT);
  pinMode(BUTTON_PIN, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(BUTTON_PIN), alApretarBoton, FALLING);

  servoTapa.setPeriodHertz(50);
  servoTapa.attach(SERVO_PIN, 500, 2400);
  servoTapa.write(TAPA_CERRADA);
  delay(500);
  apagarServo();  // queda apagado hasta que se apriete el boton

  Wire.begin(SDA_PIN, SCL_PIN);
  u8g2.begin();
  u8g2.clearBuffer();
  u8g2.setFont(u8g2_font_6x12_tf);
  u8g2.drawStr(10, 28, "Iniciando tacho...");
  u8g2.drawStr(10, 43, "Conectando WiFi");
  u8g2.sendBuffer();

  conectarWiFi();
}

// ---------- LOOP: se repite todo el tiempo ----------
// medir -> calcular estado -> atender el boton -> mostrar -> guardar en la nube
void loop() {
  distancia = medirDistancia();
  actualizarEstado();
  controlarTapa();
  mostrarPantalla();

  // guarda si pasaron 30 seg o si el nivel cambio (minimo 3 seg entre envios)
  unsigned long desdeEnvio = millis() - ultimoEnvio;
  bool cambioNivel = ultimoNivelEnviado < 0 ||
                     abs(nivelLlenado - ultimoNivelEnviado) >= CAMBIO_MINIMO_NIVEL;

  // en modo vaciado la tapa queda abierta y la medicion no sirve, no se guarda
  if (!modoVaciado && distancia >= 0 && (desdeEnvio >= INTERVALO_ENVIO || (cambioNivel && desdeEnvio >= 3000))) {
    guardarMedicion();
  }

  // la pantalla de la web: al momento si cambia algo (minimo 1 seg entre envios), y cada 15 seg igual
  unsigned long desdePantalla = millis() - ultimoEnvioPantalla;
  bool cambioPantalla = modoPantalla() != ultimoModoPantalla ||
                        estadoTacho != ultimoEstadoPantalla ||
                        abs(nivelLlenado - ultimoNivelPantalla) >= 5;
  if (desdePantalla >= INTERVALO_PANTALLA || (cambioPantalla && desdePantalla >= 1000)) {
    enviarPantalla();
  }

  // monitor serie, para ver los valores desde la compu.
  // solo escribe si hay lugar: si la compu esta prendida pero nadie abrio el monitor,
  // el ESP32 se quedaba esperando y todo andaba lento
  if (Serial.availableForWrite() > 60) {
    Serial.print("Distancia: ");
    Serial.print(distancia);
    Serial.print(" cm | Estado: ");
    Serial.print(estadoTacho);
    Serial.print(" | Capacidad: ");
    Serial.print(nivelLlenado);
    Serial.println("%");
  }

  delay(100);
}
