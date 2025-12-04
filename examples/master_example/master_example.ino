#include <Arduino.h>
#define ESP_NOW_NO_GLOBALS
#include "../../src/EspNowNode.cpp"

// 1. Define Node Type and Count
DEFINE_MASTER();
DEFINE_SLAVE_COUNT(3); 
DEFINE_NETWORK_ID(12); // Unique Network ID for this system 

// 2. Define a User Message
// Type: 0=Master Broadcast, 1=Slave Confirmation, 2=Summary Report
DEFINE_MESSAGE(MyMessage,
  uint8_t type; 
  int number;
  float value;
  char text[64];
);

// 3. Define Callback Function (Optional for Master)
void onMessage(void* msg, uint8_t msgType, uint8_t originID, bool isMeshed) {
  if (msgType == MyMessage::TYPE_ID) {
    MyMessage* m = (MyMessage*)msg;
    
    if (m->type == 2) { // Summary Report
        Serial.printf("Master Received Summary from %d: %s\n", originID, m->text);
    }
    else {
        Serial.printf("Master Received from %d (Meshed: %s): %s\n", originID, isMeshed ? "YES" : "NO", m->text);
    }
  }
}

void setup() {
  Serial.begin(115200);
  delay(1000);

  // 4. Start the Node
  Node.begin(onMessage);
}

void loop() {
  // 4. Keep the Node running
  Node.loop(); 

  // Example: Broadcast a message every 10 seconds
  static uint32_t lastSend = 0;
  if (millis() - lastSend > 10000) {
      lastSend = millis();
      
      // Check for Gaps in IDs (Simple Logic)
      // If we have 3 slaves, we expect IDs 1, 2, 3.
      // If we see ID 4 but count is 3, there is a gap.
      // Note: This requires the Master to know the highest ID seen recently.
      // Since the library doesn't expose "Highest ID" easily, we can just rely on user observation or 
      // add a manual trigger. For now, let's add a periodic "Health Check" or just a manual command.
      
      // Let's just send the broadcast
      MyMessage m;
      m.type = 0; // Master Broadcast
      m.number = random(100, 999);
      m.value = 3.14159;
      sprintf(m.text, "Hello from Master!");
      
      Serial.println("Broadcasting message...");
      Node.broadcast(m);
  }

  // Manual Renumbering Trigger (e.g., if 'r' is pressed)
  if (Serial.available()) {
      char c = Serial.read();
      if (c == 'r') {
          Serial.println("Manual Renumbering Triggered!");
          Node.triggerIDRenegotiation();
      }
  }
}
