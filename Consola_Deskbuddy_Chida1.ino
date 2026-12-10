#include <WiFi.h>
#include <PubSubClient.h>
#include <SPI.h>
#include <Adafruit_NeoPixel.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7789.h>
#include "Config.h" 

// --- PROTOTIPOS DE FUNCIÓN ---
void iniciarWiFi();
void mantenerConexionMQTT();
void recibirMensaje(char* topic, byte* payload, unsigned int length);
void encenderAro(uint32_t color);
void iniciarPantallaTFT();
void iniciarControles();
void leerEncoder();
void dibujarDashboard();
void actualizarNumerosDashboard();
void actualizarServiciosDashboard();
void dibujarMenuPrincipal(int seleccion);
void dibujarMenuServicios(int seleccion);
void dibujarMenuVMs(int seleccion);
void dibujarMenuAcciones(int seleccion, int idTarget);
void dibujarMenuConfirmacion(int seleccion, int idAccion, int idTarget);
void dibujarMenuDetalles(int idServicio);
void dibujarVistaSystem();
void limpiarPantalla();
void mostrarMensajeFeedback(String mensaje);
bool estamosEnDashboard();
bool estamosEnServicios();
bool estamosEnDetalles();
bool estamosEnSystem();

// --- OBJETOS GLOBALES ---
WiFiClient espClient;
PubSubClient client(espClient);

Adafruit_ST7789 tft = Adafruit_ST7789(&SPI, TFT_CS, TFT_DC, TFT_RST);
Adafruit_NeoPixel aro = Adafruit_NeoPixel(12, PIN_NEOPIXEL, NEO_GRB + NEO_KHZ800);

uint32_t COLOR_VERDE, COLOR_AZUL, COLOR_AMARILLO, COLOR_MORADO;

// Telemetría Principal
float rawCPU = 0, rawRAM = 0;
String valorCPU = "--", valorRAM = "--", valorServicios = "0";
int estadosServicios[15] = {0}; 
int estadosVMs[10] = {0};

// Telemetría de Detalles y System
extern String detalleCPU, detalleRAM, detalleNet, detalleIP;
extern String sysUptime, sysLoad, sysDisk;

extern int posMenu; 
extern int opcionAnterior; 
extern int servicioElegido; 

void setup() {
  Serial.begin(115200);
  delay(1000);
  
  aro.begin();
  COLOR_VERDE = aro.Color(0, 150, 0);
  COLOR_AZUL = aro.Color(0, 0, 150);
  COLOR_AMARILLO = aro.Color(150, 150, 0);
  COLOR_MORADO = aro.Color(150, 0, 150);
  
  aro.setBrightness(4);
  encenderAro(COLOR_AZUL);

  iniciarPantallaTFT();
  iniciarControles();
  
  iniciarWiFi();
  client.setServer(MQTT_SERVER, MQTT_PORT);
  client.setCallback(recibirMensaje); 
  
  encenderAro(COLOR_VERDE);
}

void loop() {
  if (!client.connected()) mantenerConexionMQTT();
  client.loop();
  leerEncoder();
}

void recibirMensaje(char* topic, byte* payload, unsigned int length) {
  String msg = ""; 
  for (int i = 0; i < length; i++) msg += (char)payload[i];
  String t = String(topic);

  if (t == "soc/telemetry/cpu") { rawCPU = msg.toFloat(); valorCPU = msg; if (estamosEnDashboard()) actualizarNumerosDashboard(); }
  else if (t == "soc/telemetry/ram") { rawRAM = msg.toFloat(); valorRAM = msg; if (estamosEnDashboard()) actualizarNumerosDashboard(); }
  else if (t == "soc/telemetry/servicios") { if (estamosEnDashboard()) actualizarServiciosDashboard(); }
  
  else if (t.startsWith("soc/telemetry/status/")) {
    int id = t.substring(21).toInt();
    if (id < 15 && estadosServicios[id] != msg.toInt()) {
      estadosServicios[id] = msg.toInt();
      if (estamosEnServicios()) { opcionAnterior = -1; dibujarMenuServicios(posMenu); }
    }
  }
  else if (t.startsWith("soc/telemetry/vm/")) {
    int idVM = t.substring(17).toInt(); 
    if (idVM < 10 && estadosVMs[idVM] != msg.toInt()) {
      estadosVMs[idVM] = msg.toInt();
      // Opcional: Para que se refresque visualmente si estás en ese menú
      opcionAnterior = -1; 
    }
  }
  
  else if (t == "soc/telemetry/details/cpu") { detalleCPU = msg; if(estamosEnDetalles()) dibujarMenuDetalles(servicioElegido); }
  else if (t == "soc/telemetry/details/ram") { detalleRAM = msg; if(estamosEnDetalles()) dibujarMenuDetalles(servicioElegido); }
  else if (t == "soc/telemetry/details/net") { detalleNet = msg; if(estamosEnDetalles()) dibujarMenuDetalles(servicioElegido); }
  else if (t == "soc/telemetry/details/ip")  { detalleIP = msg;  if(estamosEnDetalles()) dibujarMenuDetalles(servicioElegido); }

  else if (t == "soc/telemetry/system/uptime") { sysUptime = msg; if(estamosEnSystem()) dibujarVistaSystem(); }
  else if (t == "soc/telemetry/system/load")   { sysLoad = msg;   if(estamosEnSystem()) dibujarVistaSystem(); }
  else if (t == "soc/telemetry/system/disk")   { sysDisk = msg;   if(estamosEnSystem()) dibujarVistaSystem(); }

}

void encenderAro(uint32_t c) { for(int i=0; i<12; i++) aro.setPixelColor(i, c); aro.show(); }
