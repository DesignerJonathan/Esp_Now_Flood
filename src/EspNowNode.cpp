#include "EspNowLongRange.h"
#include "EspNowNode_Internal.h"

#include <esp_wifi.h>
#include <esp_now.h>
#include <WiFi.h>

// Weak defaults
#ifndef ESP_NOW_NO_GLOBALS
bool __attribute__((weak)) NODE_IS_MASTER = false;
uint8_t __attribute__((weak)) NODE_MAX_SLAVES = 1;
uint16_t __attribute__((weak)) NODE_NETWORK_ID = 0;
#endif

NodeState _node;
EspNowNodeClass Node;

static const uint8_t broadcastAddress[] = {0xFF,0xFF,0xFF,0xFF,0xFF,0xFF};

// Forward declarations
static void onDataRecv(const esp_now_recv_info_t *info, const uint8_t *incomingData, int len);
static void onDataSent(const wifi_tx_info_t *info, esp_now_send_status_t status);
static void handleInternal(MeshPacket &p);
static void handleUser(MeshPacket &p);
static void negotiateID();

uint32_t generateMsgID() {
    static uint32_t counter = 1;
    return counter++;
}

// =====================================================
// REFRESH MASK
// =====================================================
static void refreshMask() {
    _node.expectedMask = 0;
    // Always include ourselves
    if (_node.myID > 0 && _node.myID < 64) {
        _node.expectedMask |= (1ULL << _node.myID);
        _node.lastSeen[_node.myID] = millis();
    }

    for (int i=1; i<64; i++) {
        if (i == _node.myID) continue;
        
        // If seen within last 60 seconds, mark as active
        if (millis() - _node.lastSeen[i] < 60000) {
            _node.expectedMask |= (1ULL << i);
        }
    }
}

// =====================================================
// BEGIN
// =====================================================
void EspNowNodeClass::begin(void (*onMessageCallback)(void*, uint8_t, uint8_t, bool))
{
    _node.userCallback = onMessageCallback;
    _node.maxSlaves    = NODE_MAX_SLAVES;
    _node.isMaster     = NODE_IS_MASTER;
    _node.networkID    = NODE_NETWORK_ID;

    if (WiFi.getMode() == WIFI_OFF) {
        WiFi.disconnect();
        WiFi.mode(WIFI_STA);
        esp_wifi_set_channel(6, WIFI_SECOND_CHAN_NONE);
    }

    Serial.print("MAC: ");
    Serial.println(WiFi.macAddress());

    if (esp_now_init() != ESP_OK) {
        Serial.println("ESP-NOW init failed!");
        return;
    }

    esp_now_register_recv_cb(onDataRecv);
    esp_now_register_send_cb(onDataSent);

    // Add broadcast peer
    esp_now_peer_info_t peer{};
    memcpy(peer.peer_addr, broadcastAddress, 6);
    peer.channel = 6;
    peer.ifidx = WIFI_IF_STA;
    peer.encrypt = false;
    esp_now_add_peer(&peer);

    if (_node.isMaster) {
        _node.myID = 0;
        _node.idLocked = true;
        _node.state = STATE_CONNECTED;

        Serial.println("MASTER Started");
        Serial.println("Sending Init...");

        MeshPacket p{};
        p.msg_id = generateMsgID();
        p.msg_type = MSG_TYPE_MASTER_INIT;
        p.origin_id = 0;
        p.sender_id = 0;
        p.payload[0] = _node.maxSlaves;
        p.payload_len = 1;
        sendPacket(p);
    }
    else {
        _node.state = STATE_SEARCHING;
        _node.stateStartTime = millis();
        Serial.println("SLAVE Started - Searching for Network...");
    }
}

void EspNowNodeClass::onMessage(void (*cb)(void*, uint8_t, uint8_t, bool)) {
    _node.userCallback = cb;
}

void EspNowNodeClass::loop() {
    update();
}

// =====================================================
// UPDATE
// =====================================================
void EspNowNodeClass::update() {
    
    // Master Logic
    if (_node.isMaster) {
        // Master is always connected
        return; 
    }

    // Slave Logic State Machine
    switch (_node.state) {
        
        case STATE_SEARCHING:
            if (millis() - _node.lastSearchTime > 2000) {
                _node.lastSearchTime = millis();
                Serial.println("Searching for network...");
                
                MeshPacket p{};
                p.msg_id = generateMsgID();
                p.msg_type = MSG_TYPE_DISCOVERY;
                p.origin_id = 255; 
                p.sender_id = 255;
                Node.sendPacket(p);
            }
            
            // Timeout -> Form Temporary Group
            if (millis() - _node.stateStartTime > 10000) {
                Serial.println("No Main Network found. Becoming Temp Leader.");
                _node.state = STATE_TEMP_LEADER;
                _node.myID = 200; // Temp Leader ID
                _node.idLocked = true;
                _node.stateStartTime = millis();
            }
            break;

        case STATE_NEGOTIATING:
             if (!_node.idLocked) {
                 negotiateID();
             } else {
                 _node.state = STATE_CONNECTED;
                 Serial.println("Connected to Network!");
             }
             break;

        case STATE_CONNECTED:
            if (_node.myID > 0) {
                static unsigned long lastGossip = 0;
                static unsigned long lastReport = 0;
                
                // 1. Gossip Loop (Every 5s)
                if (millis() - lastGossip > 5000) {
                    lastGossip = millis();
                    MeshPacket p{};
                    p.msg_id = generateMsgID();
                    p.msg_type = MSG_TYPE_SLAVE_GOSSIP;
                    p.origin_id = _node.myID;
                    p.sender_id = _node.myID;
                    p.ttl = 5; // Limit gossip range
                    sendPacket(p);
                    
                    // Also mark myself in my own mask
                    if (_node.myID < 64) _node.expectedMask |= (1ULL << _node.myID);
                }

                // 2. Report Loop (Every 10s)
                if (millis() - lastReport > 10000) {
                    lastReport = millis();
                    
                    refreshMask(); // Update mask based on timeouts

                    // Check if I am the lowest ID in the known mask
                    int lowestID = -1;
                    int count = 0;
                    for (int i=1; i<64; i++) {
                        if (_node.expectedMask & (1ULL << i)) {
                            if (lowestID == -1) lowestID = i;
                            count++;
                        }
                    }

                    // If I am the reporter
                    if (lowestID == _node.myID) {
                        MeshPacket p{};
                        p.msg_id = generateMsgID();
                        p.msg_type = MSG_TYPE_AGGREGATED_STATUS;
                        p.origin_id = _node.myID;
                        p.sender_id = _node.myID;
                        p.payload[0] = count;
                        p.payload_len = 1;
                        sendPacket(p);
                    }
                }
            }
            break;

        case STATE_TEMP_LEADER:
            // Leader searches for Main Master
            if (millis() - _node.lastSearchTime > 5000) {
                _node.lastSearchTime = millis();
                Serial.println("Temp Leader searching for Main Master...");
                
                MeshPacket p{};
                p.msg_id = generateMsgID();
                p.msg_type = MSG_TYPE_DISCOVERY;
                p.origin_id = _node.myID; 
                p.sender_id = _node.myID;
                Node.sendPacket(p);
            }
            break;

        case STATE_TEMP_MEMBER:
            // Just listen and relay
            break;

        case STATE_BEACON:
            // Just listen and relay
            break;
    }
}

// =====================================================
// SEND PACKET
// =====================================================
void EspNowNodeClass::sendPacket(const MeshPacket &in)
{
    MeshPacket packet = in;
    packet.network_id = _node.networkID;
    if (packet.ttl == 0) packet.ttl = DEFAULT_TTL; // Default TTL

    esp_err_t r = esp_now_send(broadcastAddress, (uint8_t*)&packet, sizeof(packet));
    if (r != ESP_OK) {
        Serial.printf("ESP-NOW send error %d\n", r);
    }
}

// =====================================================
// FLOOD LOGIC
// =====================================================
static bool seenBefore(uint32_t id) {
    for (int i=0;i<CACHE_SIZE;i++)
        if (_node.seenIDs[i] == id) return true;
    return false;
}
static void addSeen(uint32_t id) {
    _node.seenIDs[_node.seenIdx] = id;
    _node.seenIdx = (_node.seenIdx+1) % CACHE_SIZE;
}

void EspNowNodeClass::floodPacket(MeshPacket &p) {
    if (seenBefore(p.msg_id)) return;
    addSeen(p.msg_id);

    if (p.ttl <= 1) return; // Drop packet if TTL expired
    p.ttl--;

    p.sender_id = _node.myID;

    // Relay if we are not the origin
    if (p.origin_id != _node.myID) {
        esp_now_send(broadcastAddress, (uint8_t*)&p, sizeof(p));
    }
}



// =====================================================
// RECEIVE CALLBACK — FIXED LOOPBACK
// =====================================================
static void onDataRecv(const esp_now_recv_info_t *info, const uint8_t *incoming, int len)
{
    if (len != sizeof(MeshPacket)) return;

    MeshPacket p;
    memcpy(&p, incoming, sizeof(p));

    // -----------------------------
    // 1. REAL loopback detection
    // -----------------------------
    uint8_t myMac[6];
    sscanf(WiFi.macAddress().c_str(),
           "%hhx:%hhx:%hhx:%hhx:%hhx:%hhx",
           &myMac[0], &myMac[1], &myMac[2],
           &myMac[3], &myMac[4], &myMac[5]);

    if (memcmp(info->src_addr, myMac, 6) == 0)
        return;

    // -----------------------------
    // 2. Network isolation
    // -----------------------------
    if (p.network_id != _node.networkID)
        return;

    // Update Last Seen
    if (p.origin_id > 0 && p.origin_id < 64) {
        _node.lastSeen[p.origin_id] = millis();
    }

    // -----------------------------
    // 3. Deduplication
    // -----------------------------
    if (seenBefore(p.msg_id)) return;

    // -----------------------------
    // 4. Internal or User message
    // -----------------------------
    if (p.msg_type == MSG_TYPE_USER_MSG)
        handleUser(p);
    else
        handleInternal(p);

    // -----------------------------
    // 5. Flood
    // -----------------------------
    Node.floodPacket(p);
}

// =====================================================
// SEND CALLBACK
// =====================================================
static void onDataSent(const wifi_tx_info_t *, esp_now_send_status_t status) {
    // silence
}

// =====================================================
// ID NEGOTIATION
// =====================================================
static void negotiateID()
{
    _node.myID = 1;
    _node.idLocked = false;

    Serial.println("Negotiating ID...");

    while (!_node.idLocked) {

        _node.negotiationToken = random(1,255);

        MeshPacket req{};
        req.msg_id = generateMsgID();
        req.msg_type = MSG_TYPE_ID_REQUEST;
        req.origin_id = 255;
        req.sender_id = 255;
        req.payload[0] = _node.myID;
        req.payload[1] = _node.negotiationToken;
        req.payload_len = 2;
        Node.sendPacket(req);

        delay(random(100,400));

        if (!_node.idLocked) {
            MeshPacket fin{};
            fin.msg_id = generateMsgID();
            fin.msg_type = MSG_TYPE_ID_FINAL;
            fin.origin_id = _node.myID;
            fin.sender_id = _node.myID;
            fin.payload[0] = _node.myID;
            fin.payload_len = 1;
            Node.sendPacket(fin);

            _node.idLocked = true;
            Serial.printf("ID Assigned: %d\n", _node.myID);

            MeshPacket s{};
            s.msg_id = generateMsgID();
            s.msg_type = MSG_TYPE_SLAVE_STATUS;
            s.origin_id = _node.myID;
            s.sender_id = _node.myID;
            Node.sendPacket(s);
        }
        else {
            _node.idLocked = false;
            _node.myID++;
            if (_node.myID == 0) _node.myID = 1;
        }
    }
}

// =====================================================
// INTERNAL MESSAGE HANDLER
// =====================================================
static void handleInternal(MeshPacket &p)
{
    switch(p.msg_type)
    {
        // -------------------------------------------------
        // DISCOVERY & OFFERS
        // -------------------------------------------------
        case MSG_TYPE_DISCOVERY:
            // If we are part of a network (Master, Connected, or Temp Leader), we reply
            if (_node.isMaster || _node.state == STATE_CONNECTED || _node.state == STATE_TEMP_LEADER) {
                MeshPacket resp{};
                resp.msg_id = generateMsgID();
                resp.msg_type = MSG_TYPE_OFFER;
                resp.origin_id = _node.myID;
                resp.sender_id = _node.myID;
                resp.payload[0] = (_node.isMaster || _node.state == STATE_CONNECTED) ? 1 : 0; // 1=Main, 0=Temp
                resp.payload_len = 1;
                Node.sendPacket(resp);
            }
            break;

        case MSG_TYPE_OFFER:
            // payload[0] == 1 means Main Network
            if (_node.state == STATE_SEARCHING) {
                if (p.payload[0] == 1) {
                    Serial.println("Found Main Network! Negotiating...");
                    _node.state = STATE_NEGOTIATING;
                }
            }
            else if (_node.state == STATE_TEMP_LEADER) {
                if (p.payload[0] == 1) {
                    Serial.println("Temp Leader found Main Network! Requesting Group Join...");
                    // Send Group Join Request
                    MeshPacket req{};
                    req.msg_id = generateMsgID();
                    req.msg_type = MSG_TYPE_GROUP_JOIN_REQ;
                    req.origin_id = _node.myID;
                    req.sender_id = _node.myID;
                    // Calculate group size (approximate, or just ask for max)
                    // For now, let's assume we want to fit everyone we know about + ourselves
                    req.payload[0] = 5; // Example: Ask for 5 slots
                    req.payload_len = 1;
                    Node.sendPacket(req);
                }
            }
            else if (_node.state == STATE_TEMP_MEMBER) {
                 if (p.payload[0] == 1) {
                     // Member found Master! Tell Leader.
                     Serial.println("Member found Master! Informing Leader...");
                     MeshPacket f{};
                     f.msg_id = generateMsgID();
                     f.msg_type = MSG_TYPE_FOUND_MASTER;
                     f.origin_id = _node.myID;
                     f.sender_id = _node.myID;
                     Node.sendPacket(f);
                 }
            }
            break;

        case MSG_TYPE_FOUND_MASTER:
            if (_node.state == STATE_TEMP_LEADER) {
                Serial.println("Member found Master! Requesting Group Join...");
                MeshPacket req{};
                req.msg_id = generateMsgID();
                req.msg_type = MSG_TYPE_GROUP_JOIN_REQ;
                req.origin_id = _node.myID;
                req.sender_id = _node.myID;
                req.payload[0] = 5; // Ask for 5 slots
                req.payload_len = 1;
                Node.sendPacket(req);
            }
            break;

        case MSG_TYPE_GROUP_JOIN_REQ:
            if (_node.isMaster) {
                uint8_t requested = p.payload[0];
                uint8_t current = Node.getNodeCount();
                uint8_t available = (_node.maxSlaves > current) ? (_node.maxSlaves - current) : 0;
                
                Serial.printf("Group Request: %d, Available: %d\n", requested, available);

                MeshPacket resp{};
                resp.msg_id = generateMsgID();
                resp.msg_type = MSG_TYPE_GROUP_JOIN_RESP;
                resp.origin_id = 0;
                resp.sender_id = 0;
                resp.payload[0] = available;
                resp.payload_len = 1;
                Node.sendPacket(resp);
            }
            break;

        case MSG_TYPE_GROUP_JOIN_RESP:
            if (_node.state == STATE_TEMP_LEADER) {
                uint8_t available = p.payload[0];
                Serial.printf("Master has %d slots. Distributing roles...\n", available);
                
                MeshPacket dist{};
                dist.msg_id = generateMsgID();
                dist.msg_type = MSG_TYPE_DISTRIBUTE_ROLES;
                dist.origin_id = _node.myID;
                dist.sender_id = _node.myID;
                dist.payload[0] = available;
                dist.payload_len = 1;
                Node.sendPacket(dist);

                // Leader decides for itself
                if (available > 0) {
                    _node.state = STATE_NEGOTIATING;
                } else {
                    _node.state = STATE_BEACON;
                }
            }
            break;

        case MSG_TYPE_DISTRIBUTE_ROLES:
            if (_node.state == STATE_TEMP_MEMBER) {
                uint8_t available = p.payload[0];
                // Simple logic: if my Temp ID is close enough to Leader (200), I join.
                // Leader is 200. Members are 201, 202...
                // If available = 2, Leader (200) takes 1. Member 201 takes 1.
                // So if (myID - 200) < available -> Join.
                
                if ((_node.myID - 200) < available) {
                    Serial.println("I am chosen to JOIN!");
                    _node.state = STATE_NEGOTIATING;
                } else {
                    Serial.println("I must be a BEACON.");
                    _node.state = STATE_BEACON;
                }
            }
            break;

        case MSG_TYPE_DISBAND_GROUP:
            if (_node.state == STATE_TEMP_MEMBER) {
                Serial.println("Group Disbanded. Searching for Main...");
                _node.state = STATE_SEARCHING;
                _node.stateStartTime = millis();
            }
            break;

        case MSG_TYPE_NETWORK_FULL:
            if (_node.state == STATE_NEGOTIATING) {
                Serial.println("Network Full! Switching to Beacon Mode.");
                _node.state = STATE_BEACON;
            }
            break;

        // -------------------------------------------------
        // ID NEGOTIATION (Legacy + Mesh)
        // -------------------------------------------------
        case MSG_TYPE_ID_REQUEST:
            // Only Master answers ID requests for Main Network
            if (_node.isMaster) {
                // Check capacity
                if (Node.getNodeCount() >= _node.maxSlaves) {
                    MeshPacket full{};
                    full.msg_id = generateMsgID();
                    full.msg_type = MSG_TYPE_NETWORK_FULL;
                    full.origin_id = 0;
                    full.sender_id = 0;
                    Node.sendPacket(full);
                }
                else if (_node.idLocked && _node.myID == p.payload[0]) {
                    // ID Collision check (standard)
                    MeshPacket resp{};
                    resp.msg_id = generateMsgID();
                    resp.msg_type = MSG_TYPE_ID_TAKEN;
                    resp.payload[0] = p.payload[0];
                    resp.payload_len = 1;
                    Node.sendPacket(resp);
                }
            }
            // Slaves also check for collision if they have that ID
            else if ((_node.state == STATE_CONNECTED || _node.state == STATE_TEMP_LEADER || _node.state == STATE_TEMP_MEMBER) && _node.myID == p.payload[0]) {
                 MeshPacket resp{};
                 resp.msg_id = generateMsgID();
                 resp.msg_type = MSG_TYPE_ID_TAKEN;
                 resp.payload[0] = p.payload[0];
                 resp.payload_len = 1;
                 Node.sendPacket(resp);
            }
            break;

        case MSG_TYPE_ID_TAKEN:
            if (_node.state == STATE_NEGOTIATING) {
                _node.idLocked = true; // Signal to the negotiator loop that this ID is taken
            }
            break;

        case MSG_TYPE_ID_FINAL:
            if (_node.state == STATE_CONNECTED && _node.myID == p.payload[0]) {
                 // Someone else claimed my ID?
                 // For now, ignore or reset.
            }
            break;

        case MSG_TYPE_MASTER_INIT:
            if (_node.state == STATE_SEARCHING) {
                Serial.println("Received INIT. Negotiating...");
                _node.state = STATE_NEGOTIATING;
            }
            else if (_node.state == STATE_CONNECTED) {
                // Check for Force Reset Flag
                if (p.payload_len > 1 && p.payload[1] == 1) {
                    Serial.println("Master Forced ID Reset. Negotiating...");
                    _node.state = STATE_NEGOTIATING;
                    _node.myID = 0;
                    _node.idLocked = false;
                    return;
                }

                // Dynamic Reconfiguration
                uint8_t newMax = p.payload[0];
                if (newMax != _node.maxSlaves) {
                    Serial.printf("Master Updated Max Slaves: %d -> %d\n", _node.maxSlaves, newMax);
                    _node.maxSlaves = newMax;
                    
                    // If I am now out of bounds, I must leave
                    if (_node.myID > _node.maxSlaves) {
                        Serial.println("I am no longer allowed. Resetting...");
                        _node.state = STATE_SEARCHING;
                        _node.myID = 0;
                        _node.idLocked = false;
                        _node.stateStartTime = millis();
                    }
                }
            }
            break;

        case MSG_TYPE_SLAVE_STATUS:
            // Legacy individual status - Master ignores if using Aggregated
            if (_node.isMaster) {
                // Serial.printf("Slave %d Alive\n", p.origin_id);
            }
            break;

        case MSG_TYPE_SLAVE_GOSSIP:
            if (!_node.isMaster) {
                // Update local bitmap of active slaves
                // Simple implementation: just mark bit corresponding to ID
                if (p.origin_id < 64) {
                    _node.expectedMask |= (1ULL << p.origin_id);
                }
            }
            break;

        case MSG_TYPE_AGGREGATED_STATUS:
            if (_node.isMaster) {
                uint8_t count = p.payload[0];
                // Serial.printf("Active Slaves: %d\n", count); // Disabled to avoid confusion with user sketch aggregation
            }
            break;

        case MSG_TYPE_SLAVE_DATA:
            if (_node.isMaster) return; // Master ignores
            handleUser(p);
            break;
    }
}

// =====================================================
// USER MESSAGE
// =====================================================
static void handleUser(MeshPacket &p)
{
    bool isMeshed = (p.sender_id != p.origin_id);
    
    if (_node.userCallback)
        _node.userCallback(p.payload, p.user_msg_type, p.origin_id, isMeshed);
    else {
        if (isMeshed)
            Serial.printf("[RX Meshed] User Msg %d from %d (via %d)\n", p.user_msg_type, p.origin_id, p.sender_id);
        else
            Serial.printf("[RX Direct] User Msg %d from %d\n", p.user_msg_type, p.origin_id);
    }
}

NodeStateEnum EspNowNodeClass::getState() const {
    return _node.state;
}

bool EspNowNodeClass::isMaster() const {
    return _node.isMaster;
}

uint8_t EspNowNodeClass::getNodeID() const {
    return _node.myID;
}

uint8_t EspNowNodeClass::getNodeCount() const {
    refreshMask();
    return __builtin_popcountll(_node.expectedMask);
}

bool EspNowNodeClass::isLowestID() const {
    if (_node.isMaster) return false;
    
    refreshMask();

    // Find lowest set bit in mask
    for (int i=1; i<64; i++) {
        if (_node.expectedMask & (1ULL << i)) {
            // If the first bit we find is us, we are the lowest
            return (i == _node.myID);
        }
    }
    // Should not happen if we are in the mask, but fallback
    return true;
}
