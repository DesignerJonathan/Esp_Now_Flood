#pragma once
#include <Arduino.h>
#include "EspNowNode_Internal.h"

// =====================================================
// USER MACROS
// =====================================================
#define DEFINE_MASTER()        bool NODE_IS_MASTER = true;
#define DEFINE_SLAVE()         bool NODE_IS_MASTER = false;
#define DEFINE_SLAVE_COUNT(n)  uint8_t NODE_MAX_SLAVES = n;
#define DEFINE_NETWORK_ID(id)  uint16_t NODE_NETWORK_ID = id;

#define DEFINE_MESSAGE(name, ...) \
static constexpr uint8_t name##_TYPE_ID = __COUNTER__ + 1; \
struct name { \
    static constexpr uint8_t TYPE_ID = name##_TYPE_ID; \
    __VA_ARGS__ \
};

// External values
extern bool NODE_IS_MASTER;
extern uint8_t NODE_MAX_SLAVES;
extern uint16_t NODE_NETWORK_ID;

uint32_t generateMsgID();
extern NodeState _node;
#pragma once
#include <Arduino.h>
#include "EspNowNode_Internal.h"

// =====================================================
// USER MACROS
// =====================================================
#define DEFINE_MASTER()        bool NODE_IS_MASTER = true;
#define DEFINE_SLAVE()         bool NODE_IS_MASTER = false;
#define DEFINE_SLAVE_COUNT(n)  uint8_t NODE_MAX_SLAVES = n;
#define DEFINE_NETWORK_ID(id)  uint16_t NODE_NETWORK_ID = id;

#define DEFINE_MESSAGE(name, ...) \
static constexpr uint8_t name##_TYPE_ID = __COUNTER__ + 1; \
struct name { \
    static constexpr uint8_t TYPE_ID = name##_TYPE_ID; \
    __VA_ARGS__ \
};

// External values
extern bool NODE_IS_MASTER;
extern uint8_t NODE_MAX_SLAVES;
extern uint16_t NODE_NETWORK_ID;

uint32_t generateMsgID();
extern NodeState _node;

// =====================================================
// MAIN CLASS
// =====================================================
class EspNowNodeClass {
public:
    void begin(void (*onMessageCallback)(void* msg, uint8_t msgType, uint8_t originID, bool isMeshed) = nullptr);
    void onMessage(void (*onMessageCallback)(void* msg, uint8_t msgType, uint8_t originID, bool isMeshed));
    void loop();
    void update();

    void sendTestMessage(uint8_t targetID);
    void triggerManualInit();

    template<typename T>
    void broadcast(const T& msg) {
        MeshPacket p{};
        p.msg_id = generateMsgID();
        p.msg_type = MSG_TYPE_USER_MSG;
        p.user_msg_type = T::TYPE_ID;
        p.origin_id = _node.myID;
        p.sender_id = _node.myID;
        memcpy(p.payload, &msg, sizeof(T));
        p.payload_len = sizeof(T);
        sendPacket(p);
    }

    template<typename T>
    void broadcastToSlaves(const T& msg) {
        MeshPacket p{};
        p.msg_id = generateMsgID();
        p.msg_type = MSG_TYPE_SLAVE_DATA; // Master ignores this
        p.user_msg_type = T::TYPE_ID;
        p.origin_id = _node.myID;
        p.sender_id = _node.myID;
        memcpy(p.payload, &msg, sizeof(T));
        p.payload_len = sizeof(T);
        sendPacket(p);
    }

    bool isMaster() const;
    bool isLowestID() const;
    uint8_t getNodeID() const;
    uint8_t getNodeCount() const;

    void sendPacket(const MeshPacket &p);
    void floodPacket(MeshPacket &p);

    void triggerIDRenegotiation() {
        if (!_node.isMaster) return;
        MeshPacket p{};
        p.msg_id = generateMsgID();
        p.msg_type = MSG_TYPE_MASTER_INIT;
        p.origin_id = 0;
        p.sender_id = 0;
        p.payload[0] = _node.maxSlaves;
        p.payload[1] = 1; // Force Reset Flag
        p.payload_len = 2;
        sendPacket(p);
    }

    NodeStateEnum getState() const;
};

extern EspNowNodeClass Node;
