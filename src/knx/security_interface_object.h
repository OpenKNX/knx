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

class SecurityInterfaceObject: public InterfaceObject
{
public:
  SecurityInterfaceObject();

  void masterReset(EraseCode eraseCode, uint8_t channel) override;

  bool isSecurityModeEnabled();

  bool isLoaded();

  static const uint8_t* fdsk();                       // returns the factory default setup key (FDSK)
  const uint8_t* toolKey();                           // returns single tool key (ETS)
  const uint8_t* p2pKey(uint16_t addressIndex);       // returns p2p key for IA index
  const uint8_t* groupKey(uint16_t addressIndex);     // returns group key for group address index

  uint16_t indAddressIndex(uint16_t indAddr);         // returns 1-based index of address in security IA table

  void setSequenceNumber(bool toolAccess, uint64_t seqNum);
  uint64_t getLastValidSequenceNumber(uint16_t deviceAddr);
  void setLastValidSequenceNumber(uint16_t deviceAddr, uint64_t seqNum);

  DataSecurity getGroupObjectSecurity(uint16_t index);

  LoadState loadState();
  uint8_t* save(uint8_t* buffer) override;
  const uint8_t* restore(const uint8_t* buffer) override;
  uint16_t saveSize() override;
  void saveTo(SaveSink& sink) override;

private:
  void setSecurityMode(bool enabled);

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
