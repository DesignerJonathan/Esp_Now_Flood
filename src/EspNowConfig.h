#pragma once

// =============================
// DEVICE ROLE
// =============================
#define IS_MASTER false     // set to true in master sketch
#define MAX_SLAVES 5

// =============================
// MESSAGE TYPES
// =============================
enum MessageType : uint8_t {
    MSG_INIT = 1,       // master → slaves
    MSG_FLOOD = 2,      // slaves flood to each other
    MSG_READY = 3,      // slaves → master
    MSG_USER = 4        // your SensorData messages
};

struct SensorData {
    uint32_t messageId;
    float temperature;
    bool status_led_on;
};
