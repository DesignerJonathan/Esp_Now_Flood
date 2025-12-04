#pragma once
#include <Arduino.h>
#include <esp_now.h>
#include <WiFi.h>

#define MAX_NODES        64
#define ID_REQUEST_RETRY 200
#define DEFAULT_TTL      10

// =====================================================
// Internal Message Types
// =====================================================
enum InternalMsgType : uint8_t {
    MSG_TYPE_ID_REQUEST      = 1,
    MSG_TYPE_ID_TAKEN        = 2,
    MSG_TYPE_ID_FINAL        = 3,
    MSG_TYPE_USER_MSG        = 4,
    MSG_TYPE_MASTER_INIT     = 5,
    MSG_TYPE_SLAVE_STATUS    = 6,
    MSG_TYPE_MASTER_TEST     = 7,
    MSG_TYPE_SLAVE_TEST_RESPONSE = 8,
    MSG_TYPE_SLAVE_DATA      = 9,
    
    // New Advanced Mesh Types
    MSG_TYPE_DISCOVERY       = 10, // "Is anyone there?"
    MSG_TYPE_OFFER           = 11, // "I am here, part of Network X"
    MSG_TYPE_NETWORK_FULL    = 12, // "No ID for you, go Beacon"
    MSG_TYPE_DISBAND_GROUP   = 13, // "Found Master, dissolve temp group"
    
    // Hive Mind Types
    MSG_TYPE_FOUND_MASTER    = 20, // Member -> Leader
    MSG_TYPE_GROUP_JOIN_REQ  = 21, // Leader -> Master
    MSG_TYPE_GROUP_JOIN_RESP = 22, // Master -> Leader
    MSG_TYPE_DISTRIBUTE_ROLES= 23, // Leader -> Group
    MSG_TYPE_SLAVE_GOSSIP    = 14,
    MSG_TYPE_AGGREGATED_STATUS = 15,
};

// =====================================================
// Node States
// =====================================================
enum NodeStateEnum : uint8_t {
    STATE_IDLE,          // Just started
    STATE_SEARCHING,     // Looking for any network
    STATE_NEGOTIATING,   // Found network, asking for ID
    STATE_CONNECTED,     // Normal operation (Slave or Master)
    STATE_TEMP_LEADER,   // Leading a temporary group
    STATE_TEMP_MEMBER,   // Member of a temporary group
    STATE_BEACON         // Network full, acting as relay only
};

// =====================================================
// ESP-NOW Mesh Packet
// =====================================================
struct MeshPacket {
    uint32_t msg_id;
    uint16_t network_id;     // used for system isolation
    uint8_t  msg_type;
    uint8_t  user_msg_type;
    uint8_t  origin_id;
    uint8_t  sender_id;
    uint8_t  ttl;            // Time To Live for relaying
    uint64_t bitmap;
    uint8_t  payload[200];
    uint16_t payload_len;
};

typedef void (*UserMsgCallback)(void* msg, uint8_t msgType, uint8_t originID, bool isMeshed);

// =====================================================
// Node State
// =====================================================
#define CACHE_SIZE 30

struct NodeState {
    uint16_t networkID = 0;
    uint8_t myID = 0;
    uint8_t maxSlaves = 1;
    bool isMaster = false;

    NodeStateEnum state = STATE_IDLE;

    uint64_t expectedMask = 0;
    uint32_t lastSeen[MAX_NODES];

    volatile bool idLocked = false;
    volatile bool idConflict = false;
    
    // Negotiation / Discovery
    uint8_t negotiationToken;
    uint32_t lastSearchTime = 0;
    uint32_t stateStartTime = 0;

    // Flood de-duplication cache
    uint32_t seenIDs[CACHE_SIZE];
    uint8_t  seenIdx = 0;

    uint32_t lastInitTime = 0;

    UserMsgCallback userCallback = nullptr;
};

extern NodeState _node;
