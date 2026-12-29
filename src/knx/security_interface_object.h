#pragma once

#include "config.h"
#ifdef USE_DATASECURE

#include "interface_object.h"
#include "knx_types.h"

// Number of elements of PID_GO_SECURITY_FLAGS. ETS writes one element per group object, so this has to be at least
// the highest group object number of the application, otherwise ETS aborts the download.
// Changing it moves the table data in the non volatile memory: the device has to be programmed again.
#ifndef KNX_SECURITY_MAX_GROUP_OBJECTS
#define KNX_SECURITY_MAX_GROUP_OBJECTS 256
#endif
static_assert(KNX_SECURITY_MAX_GROUP_OBJECTS >= 1 && KNX_SECURITY_MAX_GROUP_OBJECTS <= 4095, "start_index of a property service has 12 bits");

// Number of elements of PID_GRP_KEY_TABLE (18 octets each): one key per secured group address. Has to match
// MaxSecurityGroupKeyTableEntries in the application XML, otherwise ETS writes more keys than fit and aborts the download.
// Changing it moves the table data in the non volatile memory: the device has to be programmed again.
#ifndef KNX_SECURITY_MAX_GROUP_KEYS
#define KNX_SECURITY_MAX_GROUP_KEYS 50
#endif
static_assert(KNX_SECURITY_MAX_GROUP_KEYS >= 1 && KNX_SECURITY_MAX_GROUP_KEYS <= 2047, "the save size of the security object has to fit into 16 bits");

// The sequence numbers for sending must never be reused, also not after a reset or a power failure. To not write to the
// flash with every telegram, the saved value is ahead by this number of telegrams. After a power failure it continues
// there. A restart requested via the bus saves the exact value (see saveExactSequenceNumbers()).
#ifndef KNX_SECURITY_SEQUENCE_NUMBER_STEP
#define KNX_SECURITY_SEQUENCE_NUMBER_STEP 1000
#endif
static_assert(KNX_SECURITY_SEQUENCE_NUMBER_STEP >= 200, "too many flash writes");

// The last valid sequence number of the tool is saved when the tool was quiet for this time (ms) ...
#ifndef KNX_SECURITY_TOOL_SAVE_DELAY
#define KNX_SECURITY_TOOL_SAVE_DELAY 10000
#endif
// ... but not more often than this (ms), so that a tool that polls the device does not wear out the flash
#ifndef KNX_SECURITY_TOOL_SAVE_INTERVAL
#define KNX_SECURITY_TOOL_SAVE_INTERVAL 3600000
#endif

class SecurityInterfaceObject: public InterfaceObject
{
public:
  SecurityInterfaceObject();

  void masterReset(EraseCode eraseCode, uint8_t channel) override;
  void writeProperty(PropertyID id, uint16_t start, uint8_t* data, uint8_t& count) override;

  bool isSecurityModeEnabled();

  bool isLoaded();

  static const uint8_t* fdsk();                       // returns the factory default setup key (FDSK)
  const uint8_t* toolKey();                           // returns single tool key (ETS)
  // const uint8_t* p2pKey(uint16_t addressIndex);       // returns p2p key for IA index
  const uint8_t* groupKey(uint16_t addressIndex);     // returns group key for group address index

  uint16_t indAddressIndex(uint16_t indAddr);         // returns 1-based index of address in security IA table

  uint64_t sequenceNumber();                          // returns the next sequence number for sending, there is only one for all keys (03_03_07 5.3.1)
  void setSequenceNumber(uint64_t seqNum);
  bool saveRequired();                                // true if the sequence numbers have to be saved now
  void saveExactSequenceNumbers();                    // the next save is not ahead: only right before a restart, nothing may be sent in between
  uint64_t getLastValidSequenceNumber(uint16_t deviceAddr);
  void setLastValidSequenceNumber(uint16_t deviceAddr, uint64_t seqNum);
  uint64_t getLastValidToolSequenceNumber();          // "Sequence Number for Tool Access"
  void setLastValidToolSequenceNumber(uint64_t seqNum);

  DataSecurity getGroupObjectSecurity(uint16_t index);

  LoadState loadState();
  uint8_t* save(uint8_t* buffer) override;
  const uint8_t* restore(const uint8_t* buffer) override;
  uint16_t saveSize() override;
  void saveTo(SaveSink& sink) override;

private:
  uint64_t _nextSequenceNumber = 1;  // for sending, 0 is not valid
  uint64_t _savedSequenceNumber = 0; // value in the flash, up to which the numbers may be used
  bool _saveRequired = false;
  bool _saveExact = false;

  uint64_t _lastValidToolSequenceNumber = 0;
  bool _toolSavePending = false;
  uint32_t _toolLastChange = 0;
  bool _savedOnce = false; // since the start
  uint32_t _lastSave = 0;

  void writeSequenceNumber(PropertyID id, uint64_t seqNum);
  uint64_t readSequenceNumber(PropertyID id);
  void beginSave();
  void endSave();

  void setSecurityMode(bool enabled);
  void clearTable(PropertyID id);

  void clearFailureLog();
  void getFailureCounters(uint8_t* data);
  uint8_t getFromFailureLogByIndex(uint8_t index, uint8_t* data, uint8_t maxDataLen);

  void errorCode(ErrorCode errorCode);

  void loadEvent(const uint8_t* data);
  void loadEventUnloaded(const uint8_t* data);
  void loadEventLoading(const uint8_t* data);
  void loadEventLoaded(const uint8_t* data);
  void loadEventError(const uint8_t* data);

  void loadState(LoadState newState);
  LoadState _state = LS_UNLOADED;

  bool _securityModeEnabled {false};

  uint16_t getNumberOfElements(PropertyID propId);

  // Our FDSK
  static const uint8_t _fdsk[];
  static uint8_t _secReport[];
  static uint8_t _secReportCtrl[];
};
#endif
