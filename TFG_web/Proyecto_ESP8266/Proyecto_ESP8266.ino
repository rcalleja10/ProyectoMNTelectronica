// =====================================================================
//  CINTA TRANSPORTADORA CON ESP8266 (Wemos D1 mini)
//  Lenguaje: C++ (framework Arduino)  |  IDE: Arduino IDE 2.x
//
//  Funciones:
//   - Cuenta objetos que pasan por la cinta
//   - Barrera de seguridad LÁSER + LDR: si se interrumpe el haz, para la cinta
//   - Aviso sonoro y luminoso antes de arrancar y en emergencia
//   - Marcha/paro con pulsadores físicos y desde un dashboard web
//   - Registro de eventos visible en el dashboard
//   - Detecta atascos: si un objeto tapa el sensor de conteo demasiado tiempo, para la cinta
// =====================================================================

// ---------- LIBRERÍAS ----------
// ESP8266WiFi: permite conectar el ESP a la red WiFi.
#include <ESP8266WiFi.h>
// ESP8266WebServer: crea un servidor web dentro del ESP (nuestro dashboard).
#include <ESP8266WebServer.h>

// ---------- TIPO "BOTÓN" ----------
// Cada botón guarda su pin, su estado anterior y cuándo cambió por última vez.
// IMPORTANTE: tiene que estar aquí arriba, antes de cualquier función, porque
// el Arduino IDE genera automáticamente los prototipos de las funciones al
// principio del archivo y necesita conocer este tipo.
struct Boton { uint8_t pin; bool previo; uint32_t t; };

// ---------- CONFIGURACIÓN DE RED ----------
// Pon aquí el nombre y la contraseña de tu WiFi.
const char* WIFI_SSID = "TU_WIFI";
const char* WIFI_PASS = "TU_CLAVE";

// ---------- PINES ----------
// "const uint8_t" = número pequeño que no cambia nunca.
// D0, D1... son nombres que la placa Wemos ya conoce.
const uint8_t PIN_RELE        = D1;  // Activa el motor/cinta
const uint8_t PIN_CONTEO      = D2;  // Sensor IR que cuenta objetos
const uint8_t PIN_BARRERA     = A0;  // LDR (receptor del láser), entrada analógica
const uint8_t PIN_BUZZER      = D7;  // Zumbador de avisos
const uint8_t PIN_LED         = D0;  // LED rojo de estado
const uint8_t PIN_BTN_MARCHA  = D3;  // Pulsador de marcha / rearme
const uint8_t PIN_BTN_PARO    = D4;  // Pulsador de paro

// ---------- PARÁMETROS AJUSTABLES ----------
// Umbral de la LDR (0 a 1023). Por encima = el láser llega; por debajo = haz cortado.
// CÁMBIALO con el valor que calcules en la calibración: (X + Y) / 2
const int      UMBRAL_LDR      = 500;

const uint8_t  LECTURAS_FILTRO = 3;    // Lecturas seguidas iguales para aceptar un cambio (evita falsas alarmas)
const uint32_t TIEMPO_AVISO    = 3000; // Milisegundos de aviso antes de arrancar la cinta
const uint32_t REBOTE_CONTEO   = 80;   // Tiempo mínimo entre dos objetos (evita contar dos veces el mismo)
const uint32_t TIEMPO_ATASCO   = 3000; // Milisegundos con el sensor de conteo tapado para considerar que hay un atasco

// ---------- ESTADOS DE LA CINTA ----------
// Un "enum" es una lista de nombres. Internamente son números (0,1,2,3),
// pero así el código se lee mucho mejor.
enum Estado { PARADA, AVISO, MARCHA, EMERGENCIA, ATASCO };

// "volatile" porque la interrupción del contador también lee esta variable.
volatile Estado estado = PARADA;

// Textos para mostrar cada estado (en el mismo orden que el enum).
const char* NOMBRES[] = {"PARADA", "AVISO", "MARCHA", "EMERGENCIA", "ATASCO"};

// ---------- VARIABLES GLOBALES ----------
volatile uint32_t contador = 0;     // Objetos contados (volatile: la modifica la interrupción)
volatile uint32_t ultimoObjeto = 0; // Momento del último objeto contado
uint32_t paros = 0;                 // Número de paros por emergencia
uint32_t atascos = 0;               // Número de atascos detectados
uint32_t inicioAviso = 0;           // Momento en que empezó el aviso previo
int lecturaLdr = 0;                 // Última lectura de la LDR (0 a 1023)
bool barrera = true;                // true = barrera cruzada. Empieza en true por seguridad

// Botones físicos (usan el tipo Boton declarado arriba)
Boton btnMarcha = {PIN_BTN_MARCHA, HIGH, 0};
Boton btnParo   = {PIN_BTN_PARO,   HIGH, 0};

// Objeto servidor web escuchando en el puerto 80 (el estándar de las webs).
ESP8266WebServer server(80);

// =====================================================================
//  REGISTRO DE EVENTOS
//  Guarda los últimos 12 mensajes con la hora desde el encendido.
// =====================================================================
const uint8_t MAX_EV = 12;
String eventos[MAX_EV]; // Lista de mensajes
uint8_t nEv = 0;        // Cuántos mensajes hay guardados

void registrar(const String& msg) {
  // Convierte los milisegundos desde el arranque en horas:minutos:segundos
  uint32_t s = millis() / 1000;
  char hora[12];
  snprintf(hora, sizeof(hora), "%02u:%02u:%02u",
           (unsigned)(s / 3600), (unsigned)((s / 60) % 60), (unsigned)(s % 60));

  String linea = String(hora) + " " + msg;

  // Si la lista está llena, desplazamos todo una posición y borramos el más antiguo.
  if (nEv == MAX_EV) {
    for (uint8_t i = 1; i < MAX_EV; i++) eventos[i - 1] = eventos[i];
    nEv--;
  }
  eventos[nEv++] = linea;   // Añadimos el nuevo al final
  Serial.println(linea);    // También lo mostramos en el Monitor Serie
}

// =====================================================================
//  SENSORES
// =====================================================================

// Interrupción: el ESP ejecuta esta función AL INSTANTE cuando el sensor
// de conteo detecta un objeto, aunque esté haciendo otra cosa.
// IRAM_ATTR = obligatorio en ESP8266 para las funciones de interrupción.
void IRAM_ATTR isrConteo() {
  uint32_t t = millis();
  // Solo contamos con la cinta en marcha y respetando el tiempo antirrebote.
  if (estado == MARCHA && t - ultimoObjeto > REBOTE_CONTEO) {
    contador++;
    ultimoObjeto = t;
  }
}

// Lee la LDR y actualiza la variable "barrera".
// Se llama desde el loop(). Usa un filtro: el estado solo cambia si se
// leen LECTURAS_FILTRO valores seguidos distintos al actual.
// Así un destello de luz o una interferencia no paran la cinta por error.
void leerBarrera() {
  static uint8_t cuenta = 0;  // Lecturas seguidas que contradicen el estado actual

  lecturaLdr = analogRead(PIN_BARRERA);  // Valor de 0 a 1023


  // Valor alto = le llega el láser. Valor bajo = haz cortado (o fallo).
  bool laserLlega = (lecturaLdr > UMBRAL_LDR);
  // Si el láser NO llega, la barrera está cruzada (FAIL-SAFE: ante la duda, parar).
  bool lecturaCruzada = !laserLlega;

  if (lecturaCruzada != barrera) {
    cuenta++;                          // La lectura contradice el estado actual
    if (cuenta >= LECTURAS_FILTRO) {   // Si se repite varias veces seguidas, es real
      barrera = lecturaCruzada;
      cuenta = 0;
      registrar(barrera ? "Barrera: CRUZADA" : "Barrera: libre");
    }
  } else {
    cuenta = 0;                        // La lectura coincide: reiniciamos el filtro
  }
}

// =====================================================================
//  ACTUADORES
// =====================================================================

// Enciende o apaga el relé de la cinta.
void setRele(bool on) { digitalWrite(PIN_RELE, on ? HIGH : LOW); }

// Cambia de estado y ejecuta lo que corresponde a cada uno.
void setEstado(Estado nuevo) {
  if (nuevo == estado) return;  // Si ya estamos en ese estado, no hacemos nada
  estado = nuevo;

  switch (nuevo) {
    case PARADA:     setRele(false); break;                          // Cinta apagada
    case AVISO:      setRele(false); inicioAviso = millis(); break;  // Apagada, y guardamos cuándo empezó el aviso
    case MARCHA:     setRele(true);  break;                          // Cinta encendida
    case EMERGENCIA: setRele(false); paros++; break;                 // Apagada y sumamos un paro
    case ATASCO:     setRele(false); atascos++; break;               // Apagada y sumamos un atasco
  }
  registrar(String("Estado: ") + NOMBRES[nuevo]);
}

// Controla el zumbador y el LED según el estado (sin usar delay(), para no bloquear el programa).
void actualizarAvisos() {
  uint32_t t = millis();
  bool buzzer = false, led = false;

  // (t / 200) % 2 alterna entre 0 y 1 cada 200 ms -> parpadeo/pitido intermitente
  switch (estado) {
    case AVISO:      buzzer = (t / 200) % 2; led = buzzer; break;  // Lento antes de arrancar
    case EMERGENCIA: buzzer = (t / 100) % 2; led = buzzer; break;  // Rápido en emergencia
    case ATASCO:     buzzer = (t / 400) % 2; led = buzzer; break;  // Intermedio en atasco
    case MARCHA:     break;                                        // Todo apagado
    case PARADA:     led = true; break;                            // LED fijo = cinta parada
  }

  digitalWrite(PIN_BUZZER, buzzer);
  digitalWrite(PIN_LED, led);
}

// =====================================================================
//  ÓRDENES (sirven tanto para los botones como para la web)
// =====================================================================

void ordenMarcha() {
  // Solo se puede arrancar desde PARADA, o rearmar desde EMERGENCIA o ATASCO.
  if (estado == PARADA || estado == EMERGENCIA || estado == ATASCO) {
    if (barrera) {
      registrar("Marcha rechazada: barrera ocupada");
      return;
    }
    // Tras un atasco hay que retirar el objeto que tapa el sensor antes de rearmar.
    if (estado == ATASCO && digitalRead(PIN_CONTEO) == LOW) {
      registrar("Marcha rechazada: sensor de conteo tapado");
      return;
    }
    setEstado(AVISO);  // Primero el aviso; después pasa solo a MARCHA
  }
}

void ordenParo() { setEstado(PARADA); }

// =====================================================================
//  BOTONES FÍSICOS (con antirrebote)
// =====================================================================

// Devuelve true UNA sola vez cuando se pulsa el botón.
// Con INPUT_PULLUP: HIGH = suelto, LOW = pulsado.
bool pulsado(Boton& b) {
  bool v = digitalRead(b.pin);
  // Solo aceptamos el cambio si han pasado 50 ms desde el anterior (antirrebote).
  if (v != b.previo && millis() - b.t > 50) {
    b.t = millis();
    b.previo = v;
    return v == LOW;  // true solo al pulsar, no al soltar
  }
  return false;
}

// =====================================================================
//  PÁGINA WEB (DASHBOARD)
//  Se guarda en la memoria flash (PROGMEM) para no gastar RAM.
//  Es HTML (estructura) + CSS (estilo) + JavaScript (lógica).
// =====================================================================
const char PAGINA[] PROGMEM = R"rawliteral(
<!DOCTYPE html><html lang="es"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Cinta transportadora</title>
<style>
 /* ESTILO: colores, tamaños y distribución de las tarjetas */
 body{font-family:sans-serif;background:#111;color:#eee;margin:0;padding:16px;max-width:720px;margin:auto}
 .grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(150px,1fr));gap:12px}
 .card{background:#1e1e1e;border-radius:10px;padding:14px;text-align:center}
 .card h3{margin:0 0 6px;font-size:13px;color:#999;font-weight:normal}
 .card div{font-size:26px;font-weight:bold}
 button{font-size:16px;padding:12px 24px;margin:12px 8px 12px 0;border:0;border-radius:8px;cursor:pointer}
 #bm{background:#2e7d32;color:#fff} #bp{background:#c62828;color:#fff}
 pre{background:#1e1e1e;padding:12px;border-radius:10px;font-size:13px;overflow-x:auto}
 /* Un color distinto para cada estado */
 .PARADA{color:#ccc}.AVISO{color:#ffb300}.MARCHA{color:#66bb6a}.EMERGENCIA{color:#ef5350}.ATASCO{color:#ff7043}
</style></head><body>
<h2>Cinta transportadora</h2>

<!-- Tarjetas con los datos en tiempo real -->
<div class="grid">
 <div class="card"><h3>Estado</h3><div id="estado">-</div></div>
 <div class="card"><h3>Objetos</h3><div id="cont">-</div></div>
 <div class="card"><h3>Paros emergencia</h3><div id="paros">-</div></div>
 <div class="card"><h3>Atascos</h3><div id="atascos">-</div></div>
 <div class="card"><h3>Barrera láser</h3><div id="barrera">-</div></div>
 <div class="card"><h3>Lectura LDR</h3><div id="ldr">-</div></div>
</div>

<!-- Botones: llaman a la función cmd() con la orden correspondiente -->
<button id="bm" onclick="cmd('marcha')">MARCHA / REARME</button>
<button id="bp" onclick="cmd('paro')">PARO</button>

<h3>Registro</h3><pre id="log"></pre>

<script>
// Envía una orden al ESP (por ejemplo /api/marcha) y refresca los datos.
async function cmd(c){ await fetch('/api/'+c); actualizar(); }

// Pide al ESP los datos actuales y los pinta en las tarjetas.
async function actualizar(){
 try{
  const d = await (await fetch('/api/estado')).json();
  const e = document.getElementById('estado');
  e.textContent = d.estado; e.className = d.estado;   // Texto y color según estado
  cont.textContent = d.contador; paros.textContent = d.paros; atascos.textContent = d.atascos;
  ldr.textContent = d.ldr;                             // Lectura cruda de la LDR
  barrera.textContent = d.barrera ? 'CRUZADA' : 'LIBRE';
  barrera.style.color = d.barrera ? '#ef5350' : '#66bb6a';
  // El registro se muestra con lo más reciente arriba
  log.textContent = d.eventos.slice().reverse().join('\n');
 }catch(x){ estado.textContent='SIN CONEXIÓN'; }  // Si el ESP no responde
}
// Se actualiza solo dos veces por segundo (cada 500 ms)
setInterval(actualizar, 500); actualizar();
</script></body></html>
)rawliteral";

// Responde con los datos actuales en formato JSON (texto estructurado que entiende el navegador).
void handleEstado() {
  String j = "{\"estado\":\"" + String(NOMBRES[estado]) + "\"";
  j += ",\"contador\":" + String(contador);
  j += ",\"paros\":" + String(paros);
  j += ",\"atascos\":" + String(atascos);
  j += ",\"barrera\":" + String(barrera ? "true" : "false");
  j += ",\"ldr\":" + String(lecturaLdr);
  j += ",\"eventos\":[";
  for (uint8_t i = 0; i < nEv; i++) {
    if (i) j += ",";                  // Coma entre elementos
    j += "\"" + eventos[i] + "\"";
  }
  j += "]}";
  server.send(200, "application/json", j);
}

// =====================================================================
//  SETUP: se ejecuta UNA vez al encender o reiniciar
// =====================================================================
void setup() {
  Serial.begin(115200);  // Activa el Monitor Serie (velocidad 115200)

  // Configuramos cada pin como salida o entrada
  pinMode(PIN_RELE, OUTPUT);   setRele(false);  // Relé apagado desde el principio
  pinMode(PIN_BUZZER, OUTPUT);
  pinMode(PIN_LED, OUTPUT);
  // A0 (la LDR) es analógica y no necesita pinMode.
  // INPUT_PULLUP: resistencia interna que mantiene el pin en HIGH
  // hasta que el sensor/botón lo conecte a GND.
  pinMode(PIN_CONTEO, INPUT_PULLUP);
  pinMode(PIN_BTN_MARCHA, INPUT_PULLUP);
  pinMode(PIN_BTN_PARO, INPUT_PULLUP);

  // Interrupción: cada vez que el pin de conteo baje de HIGH a LOW (FALLING),
  // se ejecuta isrConteo().
  attachInterrupt(digitalPinToInterrupt(PIN_CONTEO), isrConteo, FALLING);

  // Conexión WiFi (modo cliente: se conecta a tu router)
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  Serial.print("Conectando");
  while (WiFi.status() != WL_CONNECTED) { delay(400); Serial.print("."); }
  Serial.println();
  Serial.print("Dashboard en: http://");
  Serial.println(WiFi.localIP());  // Esta es la dirección que escribes en el navegador

  // Rutas del servidor: qué responde el ESP a cada dirección
  server.on("/", []() { server.send_P(200, "text/html", PAGINA); });  // Página principal
  server.on("/api/estado", handleEstado);                              // Datos en JSON
  server.on("/api/marcha", []() { ordenMarcha(); server.send(200, "text/plain", "ok"); });
  server.on("/api/paro",   []() { ordenParo();   server.send(200, "text/plain", "ok"); });
  server.begin();  // Arranca el servidor

  registrar("Sistema iniciado");
}

// =====================================================================
//  LOOP: se repite sin parar mientras el ESP está encendido
// =====================================================================
void loop() {
  server.handleClient();  // Atiende las peticiones del navegador

  // 1) Lee la LDR cada 10 ms (sin usar delay para no bloquear nada).
  //    No conviene leer el pin analógico más rápido: comparte el conversor con el WiFi.
  //    Con 3 lecturas de filtro, un corte del haz se detecta en ~30 ms.
  static uint32_t ultimaLectura = 0;
  if (millis() - ultimaLectura >= 10) {
    ultimaLectura = millis();
    leerBarrera();
  }

  // 2) SEGURIDAD: si se interrumpe el haz con la cinta en marcha
  //    (o durante el aviso previo), emergencia inmediata.
  //    Esto va dentro del propio ESP: NO depende del WiFi ni de la web.
  if (barrera && (estado == MARCHA || estado == AVISO)) {
    setEstado(EMERGENCIA);
  }

  // 3) Cuando termina el aviso previo, la cinta arranca
  if (estado == AVISO && millis() - inicioAviso >= TIEMPO_AVISO) {
    setEstado(MARCHA);
  }

  // 3 bis) ATASCO: si con la cinta en marcha un objeto tapa el sensor de conteo
  //    más de TIEMPO_ATASCO, algo se ha quedado atascado: paramos la cinta.
  //    (Un objeto normal solo tapa el sensor unos instantes.)
  static uint32_t inicioBloqueo = 0;
  if (estado == MARCHA && digitalRead(PIN_CONTEO) == LOW) {
    if (inicioBloqueo == 0) inicioBloqueo = millis();
    else if (millis() - inicioBloqueo >= TIEMPO_ATASCO) setEstado(ATASCO);
  } else {
    inicioBloqueo = 0;
  }

  // 4) Botones físicos
  if (pulsado(btnMarcha)) ordenMarcha();
  if (pulsado(btnParo))   ordenParo();

  // 5) Zumbador y LED
  actualizarAvisos();
}