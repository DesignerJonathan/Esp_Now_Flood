#include <Arduino.h>
#define ESP_NOW_NO_GLOBALS
#include "../../src/EspNowNode.cpp"

// 1. Define Node Type
DEFINE_SLAVE();
DEFINE_SLAVE_COUNT(16);
DEFINE_NETWORK_ID(12); // Unique Network ID for this system

// 2. Define the SAME User Message
// Type: 0=Master Broadcast, 1=Slave Confirmation, 2=Summary Report
DEFINE_MESSAGE(MyMessage,
  uint8_t type;
  int number;
  float value;
  char text[64];
);

// Aggregation State
int confirmationCount = 0;
bool waitingForConfirmations = false;
uint32_t confirmationStartTime = 0;

// 3. Define Callback Function
void onMessage(void* msg, uint8_t msgType, uint8_t originID, bool isMeshed) {
  if (msgType == MyMessage::TYPE_ID) {
    MyMessage* m = (MyMessage*)msg;
    
    // CASE 1: Master sent a broadcast
    if (m->type == 0) {
        Serial.printf("Received Master Broadcast from %d\n", originID);
        
        // 1. Start counting (myself included)
        confirmationCount = 1;
        waitingForConfirmations = true;
        // 2. Tell other slaves "I got it"
        // Ordered Response: Wait ID * 50ms to prevent collisions and ensure order
        delay(Node.getNodeID() * 50); 
        
        MyMessage conf;
        conf.type = 1; // Slave Confirmation
        conf.number = Node.getNodeID();
        sprintf(conf.text, "Slave %d Confirming", Node.getNodeID());
        Node.broadcastToSlaves(conf);
    }
    // CASE 2: Another Slave confirmed
    else if (m->type == 1) {
        if (originID != Node.getNodeID()) {
            confirmationCount++;
            Serial.printf("Slave %d confirmed. Total: %d\n", originID, confirmationCount);
        }
    }
  }
}

void setup() {
  Serial.begin(115200);
  delay(1000);

  // 4. Start the Node with Callback
  Node.begin(onMessage);
}

void loop() {
  // 5. Keep the Node running
  Node.loop(); 

  // Aggregation Logic
  if (waitingForConfirmations) {
      if (millis() - confirmationStartTime > 5000) { // Wait 5 seconds for gossip
          waitingForConfirmations = false;
          
          // Am I the chosen one?
          if (Node.isLowestID()) {
              Serial.printf("I am the Reporter (ID %d). Sending Summary...\n", Node.getNodeID());
              
              MyMessage summary;
              summary.type = 2; // Summary
              summary.number = confirmationCount;
              sprintf(summary.text, "Slave Received Numbers: %d", confirmationCount);
              
              // Send to Master (Broadcast works, Master will pick it up)
              Node.broadcast(summary); 
          } else {
              Serial.println("I am not the Reporter. Staying silent.");
          }
      }
  }
}

