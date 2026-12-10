#include <WiFi.h>
#include <PubSubClient.h>
#include <U8g2lib.h>
#include <Wire.h>
#include <SPI.h>
#include <driver/i2s.h>
#include <Adafruit_NeoPixel.h>
#include <WiFiUdp.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7789.h>
#include "Config.h" 

// --- PROTOTIPOS DE FUNCIÓN ---
void iniciarWiFi();
void mantenerConexionMQTT();
void recibirMensaje(char* topic, byte* payload, unsigned int length);
void encenderAro(uint32_t color);
void iniciarMic();
void iniciarPantalla();
void iniciarPantallaTFT();
void dibujarCaraNormal();
void dibujarCaraEnferma();
void mostrarRespuestaOLED(String texto);
void restaurarLuffy();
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
static float dc = 0;
static float gain = 10.0f;

// --- OBJETOS GLOBALES ---
WiFiClient espClient;
PubSubClient client(espClient);
WiFiUDP udp;

U8G2_SSD1306_128X64_NONAME_F_HW_I2C u8g2(U8G2_R0, /* reset=*/ U8X8_PIN_NONE);
U8G2_SSD1306_128X64_NONAME_F_HW_I2C u8g2_luffy(U8G2_R0, /* reset=*/ U8X8_PIN_NONE);

Adafruit_ST7789 tft = Adafruit_ST7789(&SPI, TFT_CS, TFT_DC, TFT_RST);
Adafruit_NeoPixel aro = Adafruit_NeoPixel(12, PIN_NEOPIXEL, NEO_GRB + NEO_KHZ800);

uint32_t COLOR_VERDE, COLOR_AZUL, COLOR_ROJO, COLOR_AMARILLO, COLOR_MORADO;
unsigned long tiempoTextoIA = 0;
bool mostrandoTexto = false;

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
  COLOR_ROJO = aro.Color(150, 0, 0);
  COLOR_AMARILLO = aro.Color(150, 150, 0);
  COLOR_MORADO = aro.Color(150, 0, 150);
  
  pinMode(PIN_TOUCH_PTT, INPUT);
  aro.setBrightness(4);
  encenderAro(COLOR_AZUL);

  iniciarPantallaTFT();
  iniciarPantalla();
  dibujarCaraNormal(); 
  iniciarControles();
  
  iniciarWiFi();
  client.setServer(MQTT_SERVER, MQTT_PORT);
  client.setCallback(recibirMensaje); 
  
  udp.begin(5000);
  iniciarMic();
  
  encenderAro(COLOR_VERDE);
}

void loop() {
  if (!client.connected()) mantenerConexionMQTT();
  client.loop(); 
  leerEncoder(); 

  static bool grabando = false;
  int estadoTouch = digitalRead(PIN_TOUCH_PTT);

  if (estadoTouch == HIGH) {
    // 1. Reiniciar las fórmulas matemáticas a su estado "recién prendido"
    dc = 0;
    gain = 10.0f;

    // 2. Tirar la basura del buffer (Flush). 
    // Leemos el I2S una vez al vacío para vaciar la estática acumulada
    int32_t dummy[512];
    size_t dummy_bytes;
    i2s_read(I2S_NUM_1, dummy, sizeof(dummy), &dummy_bytes, 0);
    
    // 3. Limpiar explícitamente el buffer DMA del ESP-IDF
    i2s_zero_dma_buffer(I2S_NUM_1);
    if (!grabando) {
      grabando = true; 
      encenderAro(COLOR_ROJO);
      client.publish("soc/deskbuddy/audio", "START");
      mostrarRespuestaOLED("Escuchando...");
    }
    
    int32_t raw[512]; 
    size_t bytes_read;
    // REGRESAMOS AL BUS 1 QUE FUNCIONABA BIEN
    i2s_read(I2S_NUM_1, &raw, sizeof(raw), &bytes_read, portMAX_DELAY);
    
    //if (bytes_read > 0) {
    //  int16_t samples[128];
    //  for (int i = 0; i < bytes_read / 4; i++) {
    //    // TU FÓRMULA ORIGINAL: Quita 14 bits de ruido y multiplica por 8 el volumen
    //    int32_t amp = (raw[i] >> 14) * 8;
    //    samples[i] = (int16_t)constrain(amp, -32768, 32767);
    //  }
    //  
    //  udp.beginPacket(MQTT_SERVER, 5000);
    //  udp.write((uint8_t*)samples, bytes_read / 2);
    //  udp.endPacket();
    //}
    int count = bytes_read / 4;

    if (count > 0) {
        int16_t samples[512];

        for (int i = 0; i < count; i++) {
            // 1. Extraer los 24 bits reales del INMP441
            int32_t s = raw[i] >> 8;

            // 2. Filtro DC (Mata el offset y el zumbido eléctrico)
            dc = dc + 0.001f * (s - dc);
            float filtered = s - dc;

            // 3. AGC Inteligente (Sube y baja el volumen dinámicamente)
            float out = filtered * gain;
            float level = fabs(out);

            if (level > 2000000)
                gain *= 0.9995f;
            else if (level < 500000)
                gain *= 1.0005f;

            gain = constrain(gain, 4.0f, 25.0f);

            // 4. Bajar a 16-bit limpio
            out = out / 256.0f;
            out = constrain(out, -32768, 32767);
            
            samples[i] = (int16_t)out;
        }

        udp.beginPacket(MQTT_SERVER, 5000);
        udp.write((uint8_t*)samples, count * 2);
        udp.endPacket();
    }
    
  } else if (estadoTouch == LOW && grabando) {
    grabando = false; 
    encenderAro(COLOR_VERDE);
    client.publish("soc/deskbuddy/audio", "STOP");
    mostrarRespuestaOLED("Pensando...");
  }

  if (mostrandoTexto && (millis() - tiempoTextoIA > 7000)) {
    mostrandoTexto = false; 
    restaurarLuffy();
  }
  actualizarParpadeo();
}

void recibirMensaje(char* topic, byte* payload, unsigned int length) {
  String msg = ""; 
  for (int i = 0; i < length; i++) msg += (char)payload[i];
  String t = String(topic);

  if (t == "soc/deskbuddy/respuesta_texto") { mostrarRespuestaOLED(msg); tiempoTextoIA = millis(); mostrandoTexto = true; }
  else if (t == "soc/telemetry/cpu") { rawCPU = msg.toFloat(); valorCPU = msg; if (estamosEnDashboard()) actualizarNumerosDashboard(); }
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

  else if (t == "soc/deskbuddy/cara") { if (msg == "enfermo") dibujarCaraEnferma(); else if (msg == "normal") dibujarCaraNormal(); }
}

void encenderAro(uint32_t c) { for(int i=0; i<12; i++) aro.setPixelColor(i, c); aro.show(); }

void iniciarMic() {
  i2s_config_t mic_conf = { 
    /*.mode = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_RX), 
    .sample_rate = 16000, 
    .bits_per_sample = I2S_BITS_PER_SAMPLE_32BIT, 
    .channel_format = I2S_CHANNEL_FMT_ONLY_LEFT, 
    .communication_format = I2S_COMM_FORMAT_STAND_I2S, 
    .intr_alloc_flags = ESP_INTR_FLAG_LEVEL1, 
    .dma_buf_count = 4,  // Regresamos a tus 4 buffers originales
    .dma_buf_len = 128, 
    .use_apll = false */
    .mode = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_RX),
    .sample_rate = 16000,
    .bits_per_sample = I2S_BITS_PER_SAMPLE_32BIT,
    .channel_format = I2S_CHANNEL_FMT_ONLY_LEFT, // Evita la estática del canal derecho
    .communication_format = I2S_COMM_FORMAT_I2S,
    .intr_alloc_flags = ESP_INTR_FLAG_LEVEL1,
    .dma_buf_count = 8,
    .dma_buf_len = 512, // Buffers grandes para que no se corte por el WiFi
    .use_apll = true,   // Estabiliza el reloj de audio
    .tx_desc_auto_clear = false,
    .fixed_mclk = 0
  };
  i2s_pin_config_t pins = { 
    .bck_io_num = I2S_MIC_SCK, 
    .ws_io_num = I2S_MIC_WS, 
    .data_out_num = I2S_PIN_NO_CHANGE, 
    .data_in_num = I2S_MIC_SD 
  };
  
  // REGRESAMOS AL BUS 1
  i2s_driver_install(I2S_NUM_1, &mic_conf, 0, NULL); 
  i2s_set_pin(I2S_NUM_1, &pins);
}