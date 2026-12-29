#include "config.h"
#ifdef USE_DATASECURE

#include <cstring>
#include "security_interface_object.h"
#include "secure_application_layer.h"
#include "bits.h"
#include "data_property.h"
#include "callback_property.h"
#include "function_property.h"

// The saved security mode also tells the meaning of PID_TOOL_LAST_VALID_SEQUENCE_NUMBER. Older versions had a second
// sequence number for sending there and did not set this flag.
static constexpr uint8_t kSavedSecurityMode = 0x01;
static constexpr uint8_t kSavedToolLastValid = 0x02;

// Our FDSK. It is never changed from ETS. This is the permanent default tool key that is restored on every factory reset of the device.
const uint8_t SecurityInterfaceObject::_fdsk[] = {0xFF, 0xEE, 0xDD, 0xCC, 0xBB, 0xAA, 0x99, 0x88, 0x77, 0x66, 0x55, 0x44, 0x33, 0x22, 0x11, 0x00};

const uint8_t* SecurityInterfaceObject::fdsk()
{
    return _fdsk;
}

uint8_t SecurityInterfaceObject::_secReport[] = { 0x00, 0x00, 0x00 };
uint8_t SecurityInterfaceObject::_secReportCtrl[] = { 0x00, 0x00, 0x00 };

SecurityInterfaceObject::SecurityInterfaceObject()
{
    Property* properties[] =
    {
        new DataProperty( PID_OBJECT_TYPE, false, PDT_UNSIGNED_INT, 1, ReadLv3 | WriteLv0, (uint16_t)OT_SECURITY ),
        new CallbackProperty<SecurityInterfaceObject>(this, PID_LOAD_STATE_CONTROL, true, PDT_CONTROL, 1, ReadLv3 | WriteLv3,
            // ReadCallback of PID_LOAD_STATE_CONTROL
            [](SecurityInterfaceObject* obj, uint16_t start, uint8_t count, uint8_t* data) -> uint8_t {
                if (start == 0)
                {
                    // 03_03_07 3.4.4.1: element index 0 answers with the current number of elements (two octets).
                    // Returning 1 without writing it sent whatever the response buffer happened to hold.
                    uint16_t currentNoOfElements = 1;
                    pushWord(currentNoOfElements, data);
                    return 1;
                }

                data[0] = obj->_state;
                return 1;
            },
            // WriteCallback of PID_LOAD_STATE_CONTROL
            [](SecurityInterfaceObject* obj, uint16_t start, uint8_t count, const uint8_t* data) -> uint8_t {
                // see TableObject: drop a short LE_ADDITIONAL_LOAD_CONTROLS write to avoid an OOB read past the payload
                if (count == 0 || (count < 8 && data[0] == LE_ADDITIONAL_LOAD_CONTROLS)) return 1;
                obj->loadEvent(data);
                return 1;
            }),
        new FunctionProperty<SecurityInterfaceObject>(this, PID_SECURITY_MODE,
            // Command Callback of PID_SECURITY_MODE
            [](SecurityInterfaceObject* obj, uint8_t* data, uint8_t length, uint8_t* resultData, uint8_t& resultLength) -> void {
                uint8_t serviceId = data[1] & 0xff;
                if (serviceId != 0)
                {
                    resultData[0] = ReturnCodes::InvalidCommand;
                    resultLength = 1;
                    return;
                }
                if (length == 3)
                {
                    uint8_t mode = data[2];
                    if (mode > 1)
                    {
                        resultData[0] = ReturnCodes::DataVoid;
                        resultLength = 1;
                        return;
                    }
                    obj->setSecurityMode(mode == 1);
                    resultData[0] = ReturnCodes::Success;
                    resultData[1] = serviceId;
                    resultLength = 2;
                    return;
                }
                resultData[0] = ReturnCodes::GenericError;
                resultLength = 1;
            },
            // State Callback of PID_SECURITY_MODE
            [](SecurityInterfaceObject* obj, uint8_t* data, uint8_t length, uint8_t* resultData, uint8_t& resultLength) -> void {
                uint8_t serviceId = data[1] & 0xff;
                if (serviceId != 0)
                {
                    resultData[0] = ReturnCodes::InvalidCommand;
                    resultLength = 1;
                    return;
                }
                if (length == 2)
                {
                    resultData[0] = ReturnCodes::Success;
                    resultData[1] = serviceId;
                    resultData[2] = obj->isSecurityModeEnabled() ? 1 : 0;
                    resultLength = 3;
                    return;
                }
                resultData[0] = ReturnCodes::GenericError;
                resultLength = 1;
            }),
        // P2P is not supported
        // new DataProperty( PID_P2P_KEY_TABLE, true, PDT_GENERIC_20, 1, ReadLv3 | WriteLv0 ), // written by ETS
        new DataProperty( PID_GRP_KEY_TABLE, true, PDT_GENERIC_18, KNX_SECURITY_MAX_GROUP_KEYS, ReadLv3 | WriteLv0 ), // written by ETS
        new DataProperty( PID_SECURITY_INDIVIDUAL_ADDRESS_TABLE, true, PDT_GENERIC_08, 32, ReadLv3 | WriteLv0 ), // written by ETS
        new FunctionProperty<SecurityInterfaceObject>(this, PID_SECURITY_FAILURES_LOG,
            // Command Callback of PID_SECURITY_FAILURES_LOG
            [](SecurityInterfaceObject* obj, uint8_t* data, uint8_t length, uint8_t* resultData, uint8_t& resultLength) -> void {
                if (length != 3)
                {
                    resultData[0] = ReturnCodes::DataVoid;
                    resultLength = 1;
                    return;
                }
                uint8_t id = data[1];
                uint8_t info = data[2];
                if (id == 0 && info == 0)
                {
                    obj->clearFailureLog();
                    resultData[0] = ReturnCodes::Success;
                    resultData[1] = id;
                    resultLength = 2;
                    return;
                }
                resultData[0] = ReturnCodes::GenericError;
                resultLength = 1;
            },
            // State Callback of PID_SECURITY_FAILURES_LOG
            [](SecurityInterfaceObject* obj, uint8_t* data, uint8_t length, uint8_t* resultData, uint8_t& resultLength) -> void {
                if (length != 3)
                {
                    resultData[0] = ReturnCodes::DataVoid;
                    resultLength = 1;
                    return;
                }
                uint8_t id = data[1];
                uint8_t info = data[2];

                // failure counters
                if (id == 0 && info == 0)
                {
                    resultData[0] = ReturnCodes::Success;
                    resultData[1] = id;
                    resultData[2] = info;
                    obj->getFailureCounters(&resultData[3]); // Put 8 bytes in the buffer
                    resultLength = 3 + 8;
                    return;
                }
                // query latest failure by index
                else if(id == 1)
                {
                    uint8_t maxBufferSize = resultLength; // Remember the maximum buffer size of the buffer that is provided to us
                    uint8_t index = info;
                    uint8_t numBytes = obj->getFromFailureLogByIndex(index, &resultData[2], maxBufferSize);
                    if ( numBytes > 0)
                    {
                        resultData[0] = ReturnCodes::Success;
                        resultData[1] = id;
                        resultData[2] = index;
                        resultLength += numBytes;
                        resultLength = 3 + numBytes;
                        return;
                    }
                    resultData[0] = ReturnCodes::DataVoid;
                    resultData[1] = id;
                    resultLength = 2;
                    return;
                }
                resultData[0] = ReturnCodes::GenericError;
                resultLength = 1;
            }),
        new DataProperty( PID_TOOL_KEY, true, PDT_GENERIC_16, 1, ReadLv3 | WriteLv0, (uint8_t*) _fdsk ), // default is FDSK // ETS changes this property during programming from FDSK to some random key!
        new DataProperty( PID_SECURITY_REPORT, true, PDT_BITSET8, 1, ReadLv3 | WriteLv0, _secReport ), // Not implemented
        new DataProperty( PID_SECURITY_REPORT_CONTROL, true, PDT_BINARY_INFORMATION, 1, ReadLv3 | WriteLv0, _secReportCtrl ), // Not implemented
        new DataProperty( PID_SEQUENCE_NUMBER_SENDING, true, PDT_GENERIC_06, 1, ReadLv3 | WriteLv0 ), // Updated by our device accordingly
        new DataProperty( PID_ZONE_KEY_TABLE, true, PDT_GENERIC_19, 1, ReadLv3 | WriteLv0 ), // written by ETS
        new DataProperty( PID_GO_SECURITY_FLAGS, true, PDT_GENERIC_01, KNX_SECURITY_MAX_GROUP_OBJECTS, ReadLv3 | WriteLv0 ), // written by ETS
        // new DataProperty( PID_ROLE_TABLE, true, PDT_GENERIC_01, 1, ReadLv3 | WriteLv0 ), // written by ETS
        new DataProperty( PID_ERROR_CODE, false, PDT_ENUM8, 1, ReadLv3 | WriteLv0, (uint8_t)E_NO_FAULT),
        new DataProperty( PID_TOOL_LAST_VALID_SEQUENCE_NUMBER, true, PDT_GENERIC_06, 1, ReadLv3 | WriteLv0 ) // Updated by our device accordingly (non-standardized!)
    };
    initializeProperties(sizeof(properties), properties);

    // Large tables that ETS writes in many telegrams
    static_cast<DataProperty*>(property(PID_GRP_KEY_TABLE))->allocateAllElements();
    static_cast<DataProperty*>(property(PID_GO_SECURITY_FLAGS))->allocateAllElements();

    // Access Policies according to KNX 3/5/1 clause 6.3 and AN193.
    // All other properties keep the default policy 3FF/0CC.
    property(PID_LOAD_STATE_CONTROL)->policy(Policy::SecCtrl);
    property(PID_SECURITY_MODE)->policy(Policy::SecCtrl);
    // property(PID_P2P_KEY_TABLE)->policy(Policy::ToolOnly);
    property(PID_GRP_KEY_TABLE)->policy(Policy::ToolOnly);
    property(PID_SECURITY_INDIVIDUAL_ADDRESS_TABLE)->policy(Policy::ToolOnly);
    property(PID_SECURITY_FAILURES_LOG)->policy(Policy::Log);
    property(PID_TOOL_KEY)->policy(Policy::ToolWrite);
    property(PID_SECURITY_REPORT)->policy(Policy::Log);
    property(PID_SECURITY_REPORT_CONTROL)->policy(Policy::ToolOnly);
    property(PID_SEQUENCE_NUMBER_SENDING)->policy(Policy::ToolOnly);
    property(PID_ZONE_KEY_TABLE)->policy(Policy::ToolOnly);
    property(PID_GO_SECURITY_FLAGS)->policy(Policy::ToolOnly);
    // property(PID_ROLE_TABLE)->policy(Policy::SecCtrl);                    // 15F/04C (AN193 2.2.4.6)
    property(PID_TOOL_LAST_VALID_SEQUENCE_NUMBER)->policy(Policy::ToolOnly); // non-standardized, treated like PID_SEQUENCE_NUMBER_SENDING
}

uint8_t* SecurityInterfaceObject::save(uint8_t* buffer)
{
    beginSave();
    buffer = pushByte(_state, buffer);
    buffer = pushByte((_securityModeEnabled ? kSavedSecurityMode : 0) | kSavedToolLastValid, buffer);
    buffer = InterfaceObject::save(buffer);
    endSave();

    return buffer;
}

void SecurityInterfaceObject::saveTo(SaveSink& sink)
{
    beginSave();
    const uint8_t state[] = {(uint8_t)_state, (uint8_t)((_securityModeEnabled ? kSavedSecurityMode : 0) | kSavedToolLastValid)};
    sink.write(state, sizeof(state));
    savePropertiesTo(sink);
    endSave();
}

void SecurityInterfaceObject::saveExactSequenceNumbers()
{
    _saveExact = true;
}

// The property contains the next sequence number. Only for saving it is set ahead.
void SecurityInterfaceObject::beginSave()
{
    const uint64_t step = _saveExact ? 0 : KNX_SECURITY_SEQUENCE_NUMBER_STEP;
    _savedSequenceNumber = _nextSequenceNumber + step;
    writeSequenceNumber(PID_SEQUENCE_NUMBER_SENDING, _savedSequenceNumber);
    writeSequenceNumber(PID_TOOL_LAST_VALID_SEQUENCE_NUMBER, _lastValidToolSequenceNumber);
}

void SecurityInterfaceObject::endSave()
{
    writeSequenceNumber(PID_SEQUENCE_NUMBER_SENDING, _nextSequenceNumber);
    _saveRequired = false;
    _saveExact = false;
    _toolSavePending = false;
    _savedOnce = true;
    _lastSave = millis();
}

uint64_t SecurityInterfaceObject::readSequenceNumber(PropertyID id)
{
    uint8_t seqBytes[6] = {0x00};
    if (property(id)->read(1, 1, seqBytes) == 0)
        return 0;

    return sixBytesToUInt64(seqBytes);
}

const uint8_t* SecurityInterfaceObject::restore(const uint8_t* buffer)
{
    uint8_t state = 0;
    buffer = popByte(state, buffer);
    _state = (LoadState)state;

    uint8_t savedFlags = 0;
    buffer = popByte(savedFlags, buffer);
    _securityModeEnabled = (savedFlags & kSavedSecurityMode) != 0;

    buffer = InterfaceObject::restore(buffer);

    uint64_t sending = readSequenceNumber(PID_SEQUENCE_NUMBER_SENDING);
    const uint64_t tool = readSequenceNumber(PID_TOOL_LAST_VALID_SEQUENCE_NUMBER);
    if (savedFlags & kSavedToolLastValid)
    {
        _lastValidToolSequenceNumber = tool;
    }
    else
    {
        // Saved by an older version: this was the sequence number for sending with the tool key.
        // Continue with the higher one, so that no number is used twice with the same key.
        if (tool > sending)
            sending = tool;
        _lastValidToolSequenceNumber = 0;
        writeSequenceNumber(PID_TOOL_LAST_VALID_SEQUENCE_NUMBER, 0);
    }

    if (sending != 0)
    {
        _nextSequenceNumber = sending;
        _savedSequenceNumber = sending; // nothing left: the first secure telegram requires a new save
        writeSequenceNumber(PID_SEQUENCE_NUMBER_SENDING, sending);
    }

    return buffer;
}

uint16_t SecurityInterfaceObject::saveSize()
{
    return 2 + InterfaceObject::saveSize();
}

void SecurityInterfaceObject::setSecurityMode(bool enabled)
{
    print("Security mode set to: ");
    println(enabled ? "enabled" : "disabled");
    _securityModeEnabled = enabled;
}

bool SecurityInterfaceObject::isSecurityModeEnabled()
{
    return _securityModeEnabled;
}

void SecurityInterfaceObject::clearFailureLog()
{
    println("clearFailureLog()");
}

void SecurityInterfaceObject::getFailureCounters(uint8_t* data)
{
    memset(data, 0, 8);
    println("getFailureCounters()");
}

uint8_t SecurityInterfaceObject::getFromFailureLogByIndex(uint8_t index, uint8_t* data, uint8_t maxDataLen)
{
    print("getFromFailureLogByIndex(): Index: ");
    println(index);
    return 0;
}

bool SecurityInterfaceObject::isLoaded()
{
    return _state == LS_LOADED;
}

LoadState SecurityInterfaceObject::loadState()
{
    return _state;
}

void SecurityInterfaceObject::loadEvent(const uint8_t* data)
{
    switch (_state)
    {
        case LS_UNLOADED:
            loadEventUnloaded(data);
            break;
        case LS_LOADING:
            loadEventLoading(data);
            break;
        case LS_LOADED:
            loadEventLoaded(data);
            break;
        case LS_ERROR:
            loadEventError(data);
            break;
        default:
            /* do nothing */
            break;
    }
}

void SecurityInterfaceObject::loadEventUnloaded(const uint8_t* data)
{
    uint8_t event = data[0];
    switch (event)
    {
        case LE_NOOP:
        case LE_LOAD_COMPLETED:
        case LE_ADDITIONAL_LOAD_CONTROLS:
        case LE_UNLOAD:
            break;
        case LE_START_LOADING:
            loadState(LS_LOADING);
            break;
        default:
            loadState(LS_ERROR);
            errorCode(E_GOT_UNDEF_LOAD_CMD);
    }
}

void SecurityInterfaceObject::loadEventLoading(const uint8_t* data)
{
    uint8_t event = data[0];
    switch (event)
    {
        case LE_NOOP:
        case LE_START_LOADING:
            break;
        case LE_LOAD_COMPLETED:
            loadState(LS_LOADED);
            break;
        case LE_UNLOAD:
            loadState(LS_UNLOADED);
            break;
        case LE_ADDITIONAL_LOAD_CONTROLS: // Not supported here
        default:
            loadState(LS_ERROR);
            errorCode(E_GOT_UNDEF_LOAD_CMD);
    }
}

void SecurityInterfaceObject::loadEventLoaded(const uint8_t* data)
{
    uint8_t event = data[0];
    switch (event)
    {
        case LE_NOOP:
        case LE_LOAD_COMPLETED:
            break;
        case LE_START_LOADING:
            loadState(LS_LOADING);
            break;
        case LE_UNLOAD:
            loadState(LS_UNLOADED);
            break;
        case LE_ADDITIONAL_LOAD_CONTROLS:
            loadState(LS_ERROR);
            errorCode(E_INVALID_OPCODE);
            break;
        default:
            loadState(LS_ERROR);
            errorCode(E_GOT_UNDEF_LOAD_CMD);
    }
}

void SecurityInterfaceObject::loadEventError(const uint8_t* data)
{
    uint8_t event = data[0];
    switch (event)
    {
        case LE_NOOP:
        case LE_LOAD_COMPLETED:
        case LE_ADDITIONAL_LOAD_CONTROLS:
        case LE_START_LOADING:
            break;
        case LE_UNLOAD:
            loadState(LS_UNLOADED);
            break;
        default:
            loadState(LS_ERROR);
            errorCode(E_GOT_UNDEF_LOAD_CMD);
    }
}

void SecurityInterfaceObject::loadState(LoadState newState)
{
    if (newState == _state)
        return;
    //beforeStateChange(newState);
    _state = newState;
}

void SecurityInterfaceObject::errorCode(ErrorCode errorCode)
{
    uint8_t data = errorCode;
    Property* prop = property(PID_ERROR_CODE);
    prop->write(data);
}

void SecurityInterfaceObject::masterReset(EraseCode eraseCode, uint8_t channel)
{
    if (!isFactoryReset(eraseCode))
        return;

    println("Factory reset of security interface object requested.");
    setSecurityMode(false);
    loadState(LS_UNLOADED);

    // clearTable(PID_P2P_KEY_TABLE);
    clearTable(PID_GRP_KEY_TABLE);
    clearTable(PID_SECURITY_INDIVIDUAL_ADDRESS_TABLE);
    clearTable(PID_ZONE_KEY_TABLE);
    clearTable(PID_GO_SECURITY_FLAGS);
    // clearTable(PID_ROLE_TABLE);
    property(PID_TOOL_KEY)->write(1, 1, _fdsk);

    // The sequence number for sending and the last valid one of the tool are kept on purpose: the FDSK is the same after
    // every factory reset. Starting again would reuse sequence numbers with the same key and accept old telegrams.
}

void SecurityInterfaceObject::clearTable(PropertyID id)
{
    const uint16_t elements = getNumberOfElements(id);
    if (elements == 0)
        return;

    // A property with a single element can not be emptied, so always overwrite the content too
    const uint8_t zero[20] = {0}; // largest element: PDT_GENERIC_20
    for (uint16_t i = 1; i <= elements; i++)
        property(id)->write(i, 1, zero);

    const uint8_t noElements[2] = {0};
    property(id)->write(0, 1, noElements);
}

const uint8_t* SecurityInterfaceObject::toolKey()
{
    // There is only one tool key
    const uint8_t* toolKey = propertyData(PID_TOOL_KEY);
    return toolKey;
}

// P2P is not supported
// const uint8_t* SecurityInterfaceObject::p2pKey(uint16_t addressIndex)
// {
//     if (!isLoaded())
//         return nullptr;
//
//     // Get number of entries for this property
//     uint16_t numElements = getNumberOfElements(PID_P2P_KEY_TABLE);
//
//     if (numElements > 0)
//     {
//         uint8_t elementSize = propertySize(PID_P2P_KEY_TABLE);
//
//         // Search for address index
//         uint8_t entry[elementSize]; // 2 bytes index + keysize (16 bytes) + 2 bytes(roles) = 20 bytes
//         for (int i = 1; i <= numElements; i++)
//         {
//             property(PID_P2P_KEY_TABLE)->read(i, 1, entry);
//             uint16_t index = (entry[0] << 8) | entry[1];
//             if (index > addressIndex)
//             {
//                 return nullptr;
//             }
//             if (index == addressIndex)
//             {
//                 return propertyData(PID_P2P_KEY_TABLE, i) + sizeof(index);
//             }
//         }
//     }
//
//     return nullptr;
// }

const uint8_t* SecurityInterfaceObject::groupKey(uint16_t addressIndex)
{
    if (!isLoaded())
        return nullptr;

    // Get number of entries for this property
    uint16_t numElements = getNumberOfElements(PID_GRP_KEY_TABLE);

    if (numElements > 0)
    {
        uint8_t elementSize = propertySize(PID_GRP_KEY_TABLE);

        // Search for address index
        uint8_t entry[elementSize]; // 2 bytes index + keysize (16 bytes) = 18 bytes
        for (int i = 1; i <= numElements; i++)
        {
            property(PID_GRP_KEY_TABLE)->read(i, 1, entry);
            uint16_t index = ((entry[0] << 8) | entry[1]);
            if (index > addressIndex)
            {
                return nullptr;
            }
            if (index == addressIndex)
            {
                return propertyData(PID_GRP_KEY_TABLE, i) + sizeof(index);
            }
        }
    }

    return nullptr;
}

uint16_t SecurityInterfaceObject::indAddressIndex(uint16_t indAddr)
{
    // Get number of entries for this property
    uint16_t numElements = getNumberOfElements(PID_SECURITY_INDIVIDUAL_ADDRESS_TABLE);

    if (numElements > 0)
    {
        uint8_t elementSize = propertySize(PID_SECURITY_INDIVIDUAL_ADDRESS_TABLE);

        // Search for individual address
        uint8_t entry[elementSize]; // 2 bytes address + 6 bytes seqno = 8 bytes
        for (int i = 1; i <= numElements; i++)
        {
            property(PID_SECURITY_INDIVIDUAL_ADDRESS_TABLE)->read(i, 1, entry);
            uint16_t addr = (entry[0] << 8) | entry[1];
            if (addr == indAddr)
            {
                return i;
            }
        }
    }

    // Not found
    return 0;
}

uint64_t SecurityInterfaceObject::sequenceNumber()
{
    return _nextSequenceNumber;
}

void SecurityInterfaceObject::setSequenceNumber(uint64_t seqNum)
{
    // Save early enough, so that the numbers do not run out until the save is done
    static constexpr uint64_t kSaveMargin = 100;

    _nextSequenceNumber = seqNum;
    if (seqNum + kSaveMargin >= _savedSequenceNumber)
        _saveRequired = true;

    writeSequenceNumber(PID_SEQUENCE_NUMBER_SENDING, seqNum);
}

// Only used for writing over the bus
void SecurityInterfaceObject::writeProperty(PropertyID id, uint16_t start, uint8_t* data, uint8_t& count)
{
    if (id != PID_SEQUENCE_NUMBER_SENDING)
    {
        InterfaceObject::writeProperty(id, start, data, count);
        return;
    }

    // 0 is not a valid sequence number
    if (start != 1 || count != 1 || sixBytesToUInt64(data) == 0)
    {
        count = 0;
        return;
    }

    // The new value is used immediately, also for the response to this write
    setSequenceNumber(sixBytesToUInt64(data));
    _saveRequired = true; // the value in the flash can be higher than the new one
}

uint64_t SecurityInterfaceObject::getLastValidToolSequenceNumber()
{
    return _lastValidToolSequenceNumber;
}

void SecurityInterfaceObject::setLastValidToolSequenceNumber(uint64_t seqNum)
{
    _lastValidToolSequenceNumber = seqNum;
    writeSequenceNumber(PID_TOOL_LAST_VALID_SEQUENCE_NUMBER, seqNum);
    _toolSavePending = true;
    _toolLastChange = millis();
}

bool SecurityInterfaceObject::saveRequired()
{
    if (_saveRequired)
        return true;

    // Not with every telegram of the tool: one save after the tool has finished
    return _toolSavePending
        && millis() - _toolLastChange >= KNX_SECURITY_TOOL_SAVE_DELAY
        && (!_savedOnce || millis() - _lastSave >= KNX_SECURITY_TOOL_SAVE_INTERVAL);
}

void SecurityInterfaceObject::writeSequenceNumber(PropertyID id, uint64_t seqNum)
{
    uint8_t seqBytes[6] = {0x00};
    sixBytesFromUInt64(seqNum, seqBytes);
    property(id)->write(1, 1, seqBytes);
}

uint16_t SecurityInterfaceObject::getNumberOfElements(PropertyID propId)
{
    // Get number of entries for this property
    uint16_t numElements = 0;

    uint8_t data[sizeof(uint16_t)]; // is sizeof(_currentElements) which is uint16_t
    uint8_t count = property(propId)->read(0, 1, data);

    if (count > 0)
    {
        popWord(numElements, data);
    }

    return numElements;
}

uint64_t SecurityInterfaceObject::getLastValidSequenceNumber(uint16_t deviceAddr)
{
    // Get number of entries for this property
    uint16_t numElements = getNumberOfElements(PID_SECURITY_INDIVIDUAL_ADDRESS_TABLE);

    if (numElements > 0)
    {
        uint8_t elementSize = propertySize(PID_SECURITY_INDIVIDUAL_ADDRESS_TABLE);

        // Search for individual address
        uint8_t entry[elementSize]; // 2 bytes address + 6 bytes seqno = 8 bytes
        for (int i = 1; i <= numElements; i++)
        {
            property(PID_SECURITY_INDIVIDUAL_ADDRESS_TABLE)->read(i, 1, entry);
            uint16_t addr = (entry[0] << 8) | entry[1];
            if (addr == deviceAddr)
            {
                return sixBytesToUInt64(&entry[2]);
            }
        }
    }
    return 0;
}

void SecurityInterfaceObject::setLastValidSequenceNumber(uint16_t deviceAddr, uint64_t seqNum)
{
    // Get number of entries for this property
    uint16_t numElements = getNumberOfElements(PID_SECURITY_INDIVIDUAL_ADDRESS_TABLE);

    if (numElements > 0)
    {
        uint8_t elementSize = propertySize(PID_SECURITY_INDIVIDUAL_ADDRESS_TABLE);

        // Search for individual address
        uint8_t entry[elementSize]; // 2 bytes address + 6 bytes seqno = 8 bytes
        for (int i = 1; i <= numElements; i++)
        {
            property(PID_SECURITY_INDIVIDUAL_ADDRESS_TABLE)->read(i, 1, entry);
            uint16_t addr = (entry[0] << 8) | entry[1];
            if (addr == deviceAddr)
            {
                sixBytesFromUInt64(seqNum, &entry[2]);
                property(PID_SECURITY_INDIVIDUAL_ADDRESS_TABLE)->write(i, 1, entry);
            }
        }
    }
}

DataSecurity SecurityInterfaceObject::getGroupObjectSecurity(uint16_t index)
{
    // security table uses same index as group object table

    uint8_t data[propertySize(PID_GO_SECURITY_FLAGS)];

    uint8_t count = property(PID_GO_SECURITY_FLAGS)->read(index, 1, data);

    if (count > 0)
    {
        // write access flags, approved spec. AN158, p.97
        bool conf = (data[0] & 2) == 2;
        bool auth = (data[0] & 1) == 1;
        return conf ? DataSecurity::AuthConf : auth ? DataSecurity::Auth : DataSecurity::None;
    }

    return DataSecurity::None;
}

#endif

