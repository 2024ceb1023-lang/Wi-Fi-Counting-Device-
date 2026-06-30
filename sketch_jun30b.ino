#include <WiFi.h>
#include <WebServer.h>
#include <ESPmDNS.h>

// Wi-Fi credentials
const char* ssid = "IITRPR";          // Replace with your Wi-Fi SSID
const char* password = "V#6qF?pyM!bQ$%NX"; // Replace with your Wi-Fi Password
//const char* ssid = "CHENAB";          // Replace with your Wi-Fi SSID
//const char* password = "44zMf3QqdU&KC3Mv"; // Replace with your Wi-Fi Password
// const char* ssid = "Pixel_9384";          // Replace with your Wi-Fi SSID
 //const char* password = "123456789"; // Replace with your Wi-Fi Password
const int RSSI_THRESHOLD=-90;
// Create a web server on port 80
WebServer server(80);

// Define maximum number of devices
#define MAX_DEVICES 100
#define MAX_PAST_DEVICES 100
#define RSSI_HISTORY_SIZE 10 // Number of RSSI readings to store

// Structure to hold current device information
struct Device {
  String mac;
  unsigned long firstSeen;           // Timestamp when the device was first detected
  unsigned long lastSeen;            // Timestamp when the device was last detected
  int rssiHistory[RSSI_HISTORY_SIZE]; // Circular buffer for RSSI history
  int rssiIndex;                      // Current index in RSSI history
  int rssiCount;                      // Number of RSSI readings stored
  float rssiVariance;                 // Calculated variance of RSSI
  int scanCount;                      // Number of scans the device has appeared in
  bool isSmartphone;                  // Flag to indicate if the device is a smartphone
};

// Structure to hold lost device information
struct LostDevice {
  String mac;
  unsigned long durationSeconds; // Duration in seconds before the device was lost
};

// Structure to hold past device information
struct PastDevice {
  String mac;
  unsigned long durationSeconds; // Duration in seconds before the device was lost
};

// Arrays to store devices
Device detectedDevices[MAX_DEVICES];
int deviceCount = 0;

LostDevice lostDevices[MAX_DEVICES];
int lostDeviceCount = 0;
int lostDeviceIndex = 0;

PastDevice pastDevices[MAX_PAST_DEVICES];
int pastDeviceCount = 0;

int newDeviceCount = 0; // Declare globally to track new devices

// HTML content with placeholders for device count, MAC addresses, durations, and popup data
const char* htmlTemplate = R"rawliteral(
<!DOCTYPE html>
<html>
<head>
  <title>ESP32 Device Scanner</title>
  <meta charset="UTF-8">
  <meta name="viewport" content="width=device-width, initial-scale=1">
  <style>
    body {
      font-family: Arial, sans-serif;
      margin: 20px;
      background-color: #000;
      color: #fff;
      text-align: center;
    }
    h1 {
      color: #ffcc00;
    }
    table {
      width: 90%;
      margin: 20px auto;
      border-collapse: collapse;
      border-radius: 8px;
      overflow: hidden;
    }
    th, td {
      padding: 12px;
      border: 1px solid #444;
      text-align: center;
    }
    th {
      background-color: #333;
      color: #ffcc00;
    }
    tr:nth-child(even) {
      background-color: #222;
    }
    tr:nth-child(odd) {
      background-color: #111;
    }
    tr:hover {
      background-color: #444;
    }
    #refreshButton {
      padding: 10px 20px;
      font-size: 16px;
      background-color: #ffcc00;
      color: #000;
      border: none;
      border-radius: 8px;
      cursor: pointer;
      margin-top: 20px;
    }
    #refreshButton:hover {
      background-color: #ffaa00;
    }
    .smartphone {
      color: #4CAF50; /* Green color for smartphones */
      font-weight: bold;
    }
    .other {
      color: #f44336; /* Red color for other devices */
    }
  </style>
  <script>
    function refreshPage() {
      window.location.reload();
    }

    // Auto-refresh every 30 seconds
    setTimeout(refreshPage, 30000);

    // Display popup on page load
    window.onload = function() {
      var newDevices = %NEW_DEVICE_COUNT%;
      var lostDevices = %LOST_DEVICE_COUNT%;
      var lostDetails = %LOST_DEVICE_DETAILS%;

      var messages = [];

      if(newDevices > 0) {
        messages.push("New Devices Detected: " + newDevices);
      }

      if(lostDevices > 0) {
        messages.push("Devices Lost: " + lostDevices);
        for(var i = 0; i < lostDetails.length; i++) {
          messages.push(" - " + lostDetails[i].mac + " (Duration: " + lostDetails[i].duration + ")");
        }
      }

      if(messages.length > 0) {
        alert(messages.join("\\n"));
      }
    };
  </script>
</head>
<body>
  <h1>ESP32 Device Scanner</h1>
  <p>Total Devices Detected: <strong>%DEVICE_COUNT%</strong></p>
  <h2>Currently Detected Devices</h2>
  <table>
    <tr>
      <th>#</th>
      <th>MAC Address</th>
      <th>Device Type</th>
      <th>Duration</th>
    </tr>
    %DEVICE_LIST%
  </table>

  <h2>Past Devices (Top 100 by Duration)</h2>
  <table>
    <tr>
      <th>#</th>
      <th>MAC Address</th>
      <th>Duration</th>
    </tr>
    %PAST_DEVICE_LIST%
  </table>

  <button id="refreshButton" onclick="refreshPage()">Refresh</button>
</body>
</html>
)rawliteral";

// Setup Function
void setup() {
  Serial.begin(115200);
  delay(1000);

  // Connect to Wi-Fi
  WiFi.mode(WIFI_STA);
  WiFi.begin(ssid, password);
  WiFi.setTxPower(WIFI_POWER_15dBm);
  Serial.print("Connecting to Wi-Fi");
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }
  Serial.println("\nConnected to Wi-Fi!");
  Serial.print("IP Address: ");
  Serial.println(WiFi.localIP());

  // (Optional) Start mDNS for accessing via http://esp32.local
  if (MDNS.begin("esp32")) {
    Serial.println("mDNS responder started");
  }

  // Define the root path
  server.on("/", handleRoot);

  // Start the server
  server.begin();
  Serial.println("HTTP server started");

  // Initial Wi-Fi scan
  scanWiFiNetworks();
}

// Helper Function: Extract OUI from MAC address
String extractOUI(const String& mac) {
  // OUI consists of the first three octets (e.g., "00:1A:11")
  int firstColon = mac.indexOf(':');
  int secondColon = mac.indexOf(':', firstColon + 1);
  if (firstColon != -1 && secondColon != -1) {
    return mac.substring(0, secondColon);
  }
  return "";
}

// Helper Function: Check if a MAC address exists in a given list
bool isMACInList(const String& mac, const String list[], int listCount) {
  for (int i = 0; i < listCount; i++) {
    if (list[i] == mac) {
      return true;
    }
  }
  return false;
}

// Overloaded Helper Function: Get MAC addresses from detectedDevices
String* getMACList(Device list[], int listCount) {
  static String macList[MAX_DEVICES];
  for (int i = 0; i < listCount; i++) {
    macList[i] = list[i].mac;
  }
  return macList;
}

// Helper Function: Remove a device at a specific index
void removeDeviceAtIndex(int index) {
  if (index < 0 || index >= deviceCount) return; // Invalid index

  // Shift elements to the left to overwrite the removed device
  for (int i = index; i < deviceCount - 1; i++) {
    detectedDevices[i] = detectedDevices[i + 1];
  }
  deviceCount--;
}

// Helper Function: Add a past device in sorted order
void addPastDevice(String mac, unsigned long durationSeconds) {
  if(pastDeviceCount >= MAX_PAST_DEVICES) {
    // If the new device has a longer duration than the last one, replace it
    if(durationSeconds > pastDevices[MAX_PAST_DEVICES - 1].durationSeconds){
      pastDevices[MAX_PAST_DEVICES - 1].mac = mac;
      pastDevices[MAX_PAST_DEVICES - 1].durationSeconds = durationSeconds;
    } else {
      // Do not add if the new device has a shorter duration than existing past devices
      return;
    }
  } else {
    pastDevices[pastDeviceCount].mac = mac;
    pastDevices[pastDeviceCount].durationSeconds = durationSeconds;
    pastDeviceCount++;
  }

  // Sort pastDevices in descending order of durationSeconds
  // Simple insertion sort since the array is small
  for(int i = 1; i < pastDeviceCount; i++) {
    PastDevice key = pastDevices[i];
    int j = i - 1;
    while(j >= 0 && pastDevices[j].durationSeconds < key.durationSeconds) {
      pastDevices[j + 1] = pastDevices[j];
      j--;
    }
    pastDevices[j + 1] = key;
  }

  // Ensure pastDeviceCount does not exceed MAX_PAST_DEVICES
  if(pastDeviceCount > MAX_PAST_DEVICES){
    pastDeviceCount = MAX_PAST_DEVICES;
  }
}

// Function to classify device based on heuristics
bool classifyDevice(const Device& device) {
  // Define thresholds (These values may need tuning based on your environment)
  const float RSSI_VARIANCE_THRESHOLD = 4.0; // Higher variance suggests mobility
  const int SCAN_COUNT_THRESHOLD = 5;           // Devices appearing in fewer scans may be mobile

  if(device.rssiVariance > RSSI_VARIANCE_THRESHOLD && device.scanCount < SCAN_COUNT_THRESHOLD) {
    return true; // Likely a smartphone
  }
  return false;    // Likely not a smartphone
}

// Function to calculate variance of RSSI values
// Function to calculate variance of RSSI values (sample variance formula)
float calculateRSSIVariance(const Device& device) {
  // Need at least 2 readings to compute variance
  if (device.rssiCount <= 1) return 0.0;

  float sum = 0.0;
  float sumSq = 0.0;

  // Compute sum and sum of squares of RSSI readings
  for (int i = 0; i < device.rssiCount; i++) {
    sum += device.rssiHistory[i];
    sumSq += device.rssiHistory[i] * device.rssiHistory[i];
  }

  // Calculate mean RSSI value
  float mean = sum / device.rssiCount;

  // Calculate sample variance (unbiased estimate)
  float variance = (sumSq - (sum * sum) / device.rssiCount) / (device.rssiCount - 1);

  return variance;
}

// Function to handle the root path "/"
void handleRoot() {
  String htmlPage = htmlTemplate;

  // Replace %DEVICE_COUNT% with actual count
  htmlPage.replace("%DEVICE_COUNT%", String(deviceCount));

  // Build the currently detected device list rows
  String deviceList = "";
  for (int i = 0; i < deviceCount; i++) {
    unsigned long durationSeconds = (millis() - detectedDevices[i].firstSeen) / 1000;
    String durationStr = formatDuration(durationSeconds);

    String deviceType = detectedDevices[i].isSmartphone ? "<span class=\"smartphone\">Smartphone</span>" : "<span class=\"other\">Other</span>";

    deviceList += "<tr><td>" + String(i + 1) + "</td><td>" + detectedDevices[i].mac + "</td><td>" + deviceType + "</td><td>" + durationStr + "</td></tr>";
  }

  // Replace %DEVICE_LIST% with actual device rows
  htmlPage.replace("%DEVICE_LIST%", deviceList);

  // Build the past devices list rows
  String pastDeviceList = "";
  for(int i = 0; i < pastDeviceCount; i++) {
    String durationStr = formatDuration(pastDevices[i].durationSeconds);
    pastDeviceList += "<tr><td>" + String(i + 1) + "</td><td>" + pastDevices[i].mac + "</td><td>" + durationStr + "</td></tr>";
  }

  // Replace %PAST_DEVICE_LIST% with actual past device rows
  htmlPage.replace("%PAST_DEVICE_LIST%", pastDeviceList);

  // Prepare popup data
  String lostDeviceDetails = "[";
  for(int i = 0; i < lostDeviceCount; i++) {
    unsigned long durationSeconds = lostDevices[i].durationSeconds;
    String durationStr = formatDuration(durationSeconds);
    lostDeviceDetails += "{mac:\"" + lostDevices[i].mac + "\", duration:\"" + durationStr + "\"}";
    if(i < lostDeviceCount -1){
      lostDeviceDetails += ",";
    }
  }
  lostDeviceDetails += "]";

  // Replace popup placeholders
  htmlPage.replace("%NEW_DEVICE_COUNT%", String(newDeviceCount));
  htmlPage.replace("%LOST_DEVICE_COUNT%", String(lostDeviceCount));
  htmlPage.replace("%LOST_DEVICE_DETAILS%", lostDeviceDetails);

  // Send the HTML page
  server.send(200, "text/html", htmlPage);
}

// Function to format duration from seconds to "HH:MM:SS"
String formatDuration(unsigned long durationSeconds) {
  unsigned long hours = durationSeconds / 3600;
  unsigned long minutes = (durationSeconds % 3600) / 60;
  unsigned long seconds = durationSeconds % 60;

  char buffer[9];
  snprintf(buffer, sizeof(buffer), "%02lu:%02lu:%02lu", hours, minutes, seconds);
  return String(buffer);
}

unsigned long lastScanTime = 0;
const unsigned long scanInterval = 60000; // 60 seconds

// Function to scan Wi-Fi networks and update detectedDevices and deviceCount
void scanWiFiNetworks() {
  int n = WiFi.scanNetworks(false, true, false, 5000); // Perform a passive scan
  Serial.printf("Scan complete. %d networks found.\n", n);

  // Temporary array to store current scan MACs
  String currentScanMACs[MAX_DEVICES];
  int currentScanCount = 0;

  // Collect all MAC addresses from the current scan
  // Collect MAC addresses and RSSI from the current scan, but only accept stronger signals
  static int currentScanRSSI[MAX_DEVICES];
  for (int i = 0; i < n; ++i) {
    int rssi = WiFi.RSSI(i);
    if (rssi <= RSSI_THRESHOLD) {
    // ignore weak/distant device
      Serial.printf("Ignored weak BSSID %s (RSSI=%d dBm)\n", WiFi.BSSIDstr(i).c_str(), rssi);
      continue;
    }

    String macAddress = WiFi.BSSIDstr(i); // Get MAC Address
    if (currentScanCount < MAX_DEVICES) { // Prevent overflow
      currentScanMACs[currentScanCount] = macAddress;
      currentScanRSSI[currentScanCount] = rssi;
      currentScanCount++;
    } else {
      Serial.println("Current scan list is full. Increase MAX_DEVICES if needed.");
      break;
    }
  }

  // Reset counters for this scan
  lostDeviceCount = 0;
  lostDeviceIndex = 0;
  newDeviceCount = 0;

  // Process lost devices
  for (int i = deviceCount - 1; i >= 0; i--) { // Iterate backwards to safely remove elements
    if (!isMACInList(detectedDevices[i].mac, currentScanMACs, currentScanCount)) {
      Serial.printf("Device Lost: %s\n", detectedDevices[i].mac.c_str());
      // Calculate duration before loss
      unsigned long durationSeconds = (detectedDevices[i].lastSeen - detectedDevices[i].firstSeen) / 1000;
      // Store lost device details
      if(lostDeviceIndex < MAX_DEVICES){
        lostDevices[lostDeviceIndex].mac = detectedDevices[i].mac;
        lostDevices[lostDeviceIndex].durationSeconds = durationSeconds;
        lostDeviceIndex++;
        lostDeviceCount++;
      } else {
        Serial.println("Lost devices list is full. Increase MAX_DEVICES if needed.");
      }
      // Remove the device
      removeDeviceAtIndex(i);
    }
  }

  // Update existing devices and detect new ones
  for (int i = 0; i < currentScanCount; i++) {
    String mac = currentScanMACs[i];
    int deviceIndex = findDeviceIndex(mac);

    if (deviceIndex != -1) {
      // Update existing device
      detectedDevices[deviceIndex].lastSeen = millis();
      // Update RSSI history
      detectedDevices[deviceIndex].rssiHistory[detectedDevices[deviceIndex].rssiIndex] = currentScanRSSI[i];
      detectedDevices[deviceIndex].rssiIndex = (detectedDevices[deviceIndex].rssiIndex + 1) % RSSI_HISTORY_SIZE;
      if (detectedDevices[deviceIndex].rssiCount < RSSI_HISTORY_SIZE) {
        detectedDevices[deviceIndex].rssiCount++;
      }
      // Update RSSI Variance
      detectedDevices[deviceIndex].rssiVariance = calculateRSSIVariance(detectedDevices[deviceIndex]);

     Serial.printf("MAC: %s | Variance: %.2f\n", detectedDevices[deviceIndex].mac.c_str(), detectedDevices[deviceIndex].rssiVariance);


      // Update scan count
      detectedDevices[deviceIndex].scanCount++;
      // Reclassify device based on new data
      detectedDevices[deviceIndex].isSmartphone = classifyDevice(detectedDevices[deviceIndex]);
    } else {
      // Add new device
      if (deviceCount < MAX_DEVICES) { // Prevent overflow
        detectedDevices[deviceCount].mac = mac;
        detectedDevices[deviceCount].firstSeen = millis();
        detectedDevices[deviceCount].lastSeen = millis();
        // Initialize RSSI history
        detectedDevices[deviceCount].rssiHistory[0] = currentScanRSSI[i];
        detectedDevices[deviceCount].rssiIndex = 1;
        detectedDevices[deviceCount].rssiCount = 1;
        detectedDevices[deviceCount].rssiVariance = 0.0;
        detectedDevices[deviceCount].scanCount = 1;
        // Classify as smartphone based on initial data
        detectedDevices[deviceCount].isSmartphone = classifyDevice(detectedDevices[deviceCount]);
        deviceCount++;
        newDeviceCount++;
        Serial.printf("New Device Detected: %s | Smartphone: %s | Total Devices: %d\n", 
                      mac.c_str(), 
                       //detectedDevices[deviceCount - 1].isSmartphone ? "Yes" : "No",
                      "Yes",
                      deviceCount);
      } else {
        Serial.println("Device list is full. Increase MAX_DEVICES if needed.");
        break;
      }
    }
  }

  // Process lost devices to add to pastDevices
  for(int i = 0; i < lostDeviceCount; i++) {
    addPastDevice(lostDevices[i].mac, lostDevices[i].durationSeconds);
  }
}

// Function to find the index of a device in detectedDevices array
int findDeviceIndex(const String& mac) {
  for (int i = 0; i < deviceCount; i++) {
    if (detectedDevices[i].mac == mac) {
      return i;
    }
  }
  return -1; // Not found
}

// Main Loop
void loop() {
  server.handleClient();

  // Periodically scan for Wi-Fi networks
  unsigned long currentTime = millis();
  if (currentTime - lastScanTime > scanInterval) {
    lastScanTime = currentTime;
    scanWiFiNetworks();
  }
}