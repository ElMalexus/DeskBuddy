void iniciarWiFi() {
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  while (WiFi.status() != WL_CONNECTED) { delay(500); Serial.print("."); }
  Serial.println("\nWiFi OK");
}

void mantenerConexionMQTT() {
  while (!client.connected()) {
    String id = "DeskBuddy-S3-" + String(random(0xffff), HEX);
    if (client.connect(id.c_str())) {
      client.subscribe("soc/deskbuddy/#");
      client.subscribe("soc/telemetry/#"); 
    } else { 
      delay(5000); 
    }
  }
}