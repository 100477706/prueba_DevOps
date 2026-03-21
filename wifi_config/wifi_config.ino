/*Libraries*/
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <Preferences.h>
#include <PubSubClient.h>
#include <BLEDevice.h>
#include <BLEClient.h>

/*WiFi config portal*/
WebServer server(80);
DNSServer dns;
Preferences preferences;

String saved_ssid = "";
String saved_pass = "";
String cachedNetworks = "";

bool configMode = false;

/*BLE retry interval (non-blocking)*/
static unsigned long lastBleRetry = 0;
const unsigned long BLE_RETRY_INTERVAL_MS = 3000;

/*BLE + MQTT*/
String scanner_mac = "33:f0:2f:11:17:8f";

static BLEUUID serviceUUID("0000ae30-0000-1000-8000-00805f9b34fb");
static BLEUUID charUUID("0000ae02-0000-1000-8000-00805f9b34fb");

const char* mqtt_server = "broker.hivemq.com";
const char* mqtt_topic = "stock/escaner/gabriv-TFG";

WiFiClient espClient;
PubSubClient client(espClient);

/*BLE global state*/
BLEClient* pClient;
BLERemoteCharacteristic* pRemoteCharacteristic;
bool bleConnected = false;

/*================ BLE CALLBACK =================*/
static void notifyCallback(
  BLERemoteCharacteristic* pBLERemoteCharacteristic,
  uint8_t* pData,
  size_t length,
  bool isNotify) {

  String codigoLeido = "";

  for (int i = 0; i < length; i++) {
    if (pData[i] >= 32 && pData[i] <= 126) {
      codigoLeido += (char)pData[i];
    }
  }

  if (codigoLeido.length() > 0 && client.connected()) {
    client.publish(mqtt_topic, codigoLeido.c_str());
  }
}

/*================ WIFI SCAN =================*/
String scanNetworks() {

  struct Network {
    String ssid;
    int rssi;
    bool secure;
  };

  const int MAX_NETWORKS = 20;
  int n = WiFi.scanNetworks();
  if (n == 0) return "<option>No networks found</option>";
  if (n > MAX_NETWORKS) n = MAX_NETWORKS;

  Network nets[MAX_NETWORKS];

  for (int i = 0; i < n; i++) {
    nets[i].ssid = WiFi.SSID(i);
    nets[i].rssi = WiFi.RSSI(i);
    nets[i].secure = (WiFi.encryptionType(i) != WIFI_AUTH_OPEN);
  }

  // Sort by signal strength (descending)
  for (int i = 0; i < n - 1; i++) {
    for (int j = i + 1; j < n; j++) {
      if (nets[j].rssi > nets[i].rssi) {
        Network temp = nets[i];
        nets[i] = nets[j];
        nets[j] = temp;
      }
    }
  }

  String options = "";

  for (int i = 0; i < n; i++) {
    if (nets[i].ssid == "") continue;

    options += "<option value=\"";
    options += nets[i].ssid;
    options += "\">";
    options += nets[i].ssid;

    if (nets[i].secure) options += " (Secure)";

    options += "</option>";
  }

  return options;
}

/*================ WEB UI =================*/
void handleRoot() {

  String html = R"rawliteral(
<!DOCTYPE html>
<html lang="en">
<head>
  <meta charset="utf-8">
  <meta name="viewport" content="width=device-width, initial-scale=1">
  <title>Set-Up WiFi</title>
  <style>
    *, *::before, *::after { box-sizing: border-box; }
    body {
      margin: 0;
      min-height: 100vh;
      display: flex;
      align-items: center;
      justify-content: center;
      background: #f0f4f8;
      font-family: system-ui, -apple-system, "Segoe UI", Roboto, Arial, sans-serif;
    }
    .card {
      background: #fff;
      border-radius: 12px;
      box-shadow: 0 4px 24px rgba(0,0,0,0.10);
      padding: 32px 28px;
      width: 100%;
      max-width: 360px;
    }
    .card h2 {
      margin: 0 0 24px;
      font-size: 1.4rem;
      color: #1a202c;
    }
    select, input[type="password"] {
      display: block;
      width: 100%;
      padding: 10px 12px;
      margin-bottom: 14px;
      border: 1px solid #cbd5e0;
      border-radius: 8px;
      font-size: 1rem;
      color: #2d3748;
      background: #f7fafc;
    }
    select:focus, input[type="password"]:focus {
      outline: none;
      border-color: #4299e1;
      background: #fff;
    }
    button {
      display: block;
      width: 100%;
      padding: 11px;
      border: none;
      border-radius: 8px;
      font-size: 1rem;
      font-weight: 600;
      cursor: pointer;
      margin-top: 8px;
    }
    .primary { background: #4299e1; color: #fff; }
    .primary:hover { background: #3182ce; }
    .secondary { background: #e2e8f0; color: #2d3748; }
    .secondary:hover { background: #cbd5e0; }
    .danger { background: #fc8181; color: #fff; }
    .danger:hover { background: #f56565; }
    form { margin: 0; }
    form + form { margin-top: 10px; }
  </style>
</head>
<body>
  <div class="card">
    <h2>Set-Up WiFi</h2>

    <form action="/save">
      <select name="ssid">
)rawliteral";

  html += cachedNetworks;

  html += R"rawliteral(
      </select>

      <input name="pass" type="password" placeholder="Password">

      <button class="primary" type="submit">Connect</button>
    </form>

    <form action="/rescan">
      <button class="secondary">Rescan</button>
    </form>

    <form action="/reset">
      <button class="danger">Reset WiFi</button>
    </form>

  </div>
</body>
</html>
)rawliteral";

  server.send(200, "text/html", html);
}

/*================ HANDLERS =================*/
void handleSave() {
  saved_ssid = server.arg("ssid");
  saved_pass = server.arg("pass");

  preferences.begin("wifi", false);
  preferences.putString("ssid", saved_ssid);
  preferences.putString("pass", saved_pass);
  preferences.end();

  server.send(200, "text/html", "Saved. Restarting...");
  delay(2000);
  ESP.restart();
}

void handleRescan() {
  cachedNetworks = scanNetworks();
  server.sendHeader("Location", "/");
  server.send(303);
}

void handleReset() {
  preferences.begin("wifi", false);
  preferences.clear();
  preferences.end();

  server.send(200, "text/html", "WiFi cleared. Restarting...");
  delay(2000);
  ESP.restart();
}

/*================ AP MODE =================*/
void startAP() {
  WiFi.softAP("ESP32_Config");

  Serial.println("Configuration mode started");
  Serial.println(WiFi.softAPIP());

  dns.start(53, "*", WiFi.softAPIP());

  cachedNetworks = scanNetworks();

  server.on("/", handleRoot);
  server.on("/save", handleSave);
  server.on("/rescan", handleRescan);
  server.on("/reset", handleReset);

  server.begin();
}

/*================ WIFI =================*/
bool connectToWiFi() {
  preferences.begin("wifi", true);
  saved_ssid = preferences.getString("ssid", "");
  saved_pass = preferences.getString("pass", "");
  preferences.end();

  if (saved_ssid == "") {
    Serial.println("No stored WiFi");
    return false;
  }

  WiFi.mode(WIFI_STA);
  WiFi.begin(saved_ssid.c_str(), saved_pass.c_str());

  Serial.print("Connecting to ");
  Serial.println(saved_ssid);

  int tries = 0;
  while (WiFi.status() != WL_CONNECTED && tries < 15) {
    delay(500);
    Serial.print(".");
    tries++;
  }

  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("\nWiFi connected");
    Serial.println(WiFi.localIP());
    return true;
  }

  Serial.println("\nWiFi connection failed");
  return false;
}

/*WiFi reconnection with limit*/
bool reconnectWiFi() {

  int attempts = 0;

  WiFi.disconnect();
  WiFi.begin(saved_ssid.c_str(), saved_pass.c_str());

  while (WiFi.status() != WL_CONNECTED && attempts < 5) {
    delay(2000);
    Serial.print(".");
    attempts++;
  }

  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("WiFi reconnected");
    return true;
  }

  Serial.println("WiFi reconnection failed");
  return false;
}

/*================ MQTT =================*/
bool reconnectMQTT() {

  int attempts = 0;

  while (!client.connected() && attempts < 5) {

    Serial.print("Reconnecting MQTT... ");

    String clientId = "ESP32Client-";
    clientId += String(random(0xffff), HEX);

    if (client.connect(clientId.c_str())) {
      Serial.println("MQTT connected");
      return true;
    }

    Serial.print("Failed rc=");
    Serial.println(client.state());

    attempts++;
    delay(2000);
  }

  Serial.println("MQTT failed after retries");
  return false;
}

/*================ BLE =================*/
void connectBLE() {

  Serial.println("Starting BLE connection...");
  Serial.println("Searching device...");

  pClient = BLEDevice::createClient();

  if (pClient->connect(BLEAddress(scanner_mac.c_str()))) {

    Serial.println("BLE connected");
    bleConnected = true;

    BLERemoteService* pRemoteService = pClient->getService(serviceUUID);

    if (pRemoteService != nullptr) {

      pRemoteCharacteristic = pRemoteService->getCharacteristic(charUUID);

      if (pRemoteCharacteristic != nullptr && pRemoteCharacteristic->canNotify()) {
        Serial.println("BLE notifications enabled");
        pRemoteCharacteristic->registerForNotify(notifyCallback);
      } else {
        Serial.println("BLE characteristic not found or does not support notify");
      }
    } else {
      Serial.println("BLE service not found");
    }

  } else {
    Serial.println("BLE connection failed");
    bleConnected = false;
  }
}

/*================ SETUP =================*/
void setup() {
  Serial.begin(115200);
  delay(1000);

  client.setServer(mqtt_server, 1883);

  if (!connectToWiFi()) {
    startAP();
    configMode = true;
  } else {
    Serial.println("WiFi ready");

    // BLE scan starts only after WiFi is successfully connected
    BLEDevice::init("");
    connectBLE();
  }
}

/*================ LOOP =================*/
void loop() {

  if (configMode) {
    dns.processNextRequest();
    server.handleClient();
    return;
  }

  /*Check WiFi*/
  if (WiFi.status() != WL_CONNECTED) {

    Serial.println("WiFi lost, attempting reconnection");

    if (!reconnectWiFi()) {

      Serial.println("Clearing credentials and entering config mode");

      preferences.begin("wifi", false);
      preferences.clear();
      preferences.end();

      delay(1000);

      startAP();
      configMode = true;
      return;
    }
  }

  /*Check MQTT*/
  if (!client.connected()) {
    if (!reconnectMQTT()) {
      if (WiFi.status() != WL_CONNECTED) {
        Serial.println("MQTT failed due to WiFi issue");
      }
    }
  }

  client.loop();

  /*Check BLE (non-blocking retry every BLE_RETRY_INTERVAL_MS)*/
  if (!bleConnected) {
    unsigned long now = millis();
    if (now - lastBleRetry >= BLE_RETRY_INTERVAL_MS) {
      lastBleRetry = now;
      connectBLE();
    }
  }

  delay(100);
}
