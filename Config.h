#ifndef CONFIG_H
#define CONFIG_H

// --- RED WIFI ---
const char* WIFI_SSID = "WIFI_SSID_HERE"; 
const char* WIFI_PASSWORD = "WIFI_PASSWORD_HERE";
//const char* WIFI_SSID = "Xiaomi 12T"; 
//const char* WIFI_PASSWORD = "CONTRASENA_DE_WIFICELULAR";

// --- SERVIDOR MQTT ---
const char* MQTT_SERVER = "MQTT_SERVER_HERE"; 
const int MQTT_PORT = 1883;
//const char* MQTT_SERVER = "4.tcp.ngrok.io"; 
//const int MQTT_PORT = 26167;

#define TFT_CS   10
#define TFT_DC   7
#define TFT_RST  15
#define TFT_MOSI 16 
#define TFT_CLK  18 
#define TFT_MISO 17


// --- CONTROLES ---
#define PIN_CLK 4
#define PIN_DT  5
#define PIN_SW  6
#define PIN_BOTON_BACK 14
#define PIN_NEOPIXEL 21

#endif
