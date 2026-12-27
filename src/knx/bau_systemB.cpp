#include "bau_systemB.h"
#include "bits.h"
#include <stdio.h>
#include <string.h>

enum NmReadSerialNumberType
{
    NM_Read_SerialNumber_By_ProgrammingMode = 0x01,
    NM_Read_SerialNumber_By_ExFactoryState = 0x02,
    NM_Read_SerialNumber_By_PowerReset = 0x03,
    NM_Read_SerialNumber_By_ManufacturerSpecific = 0xFE,
};

static constexpr auto kFunctionPropertyResultBufferMaxSize = 0xFF;
static constexpr auto kRestartProcessTime = 3;
static constexpr uint8_t kRestartErrorAccessDenied = 0x01; // A_Restart_Response error code "access denied"
// Time between accepting an A_Restart and actually restarting. The stack keeps running in this time, so the
// TL ack and the A_Restart_Response (master reset) are sent on the bus before the device restarts.
static constexpr uint32_t kRestartDeferTime = 500;

// Largest property value a response can carry: propertyValueReadResponse builds frame(5 + length) and the
// extended response frame(9 + length); both must stay within the CemiFrame buffer.
static constexpr uint8_t kPropertyValueReadMax = 249;
static constexpr uint8_t kPropertyValueExtReadMax = 245;

// A property write may not claim more element data than the received payload carries: DataProperty::write()
// copies count * ElementSize() octets from the payload and only clamps the count against its maximum.
// Start index 0 writes the element count (2 octets), not elements.
static bool propertyPayloadFits(const Property* prop, uint16_t startIndex, uint8_t count, uint32_t length)
{
    if (startIndex == 0)
        return length >= 2;

    return (uint32_t)count * prop->ElementSize() <= length;
}

// LE_ADDITIONAL_LOAD_CONTROLS on PID_LOAD_STATE_CONTROL is read as 8 octets by the load state machine, while the
// PDT_CONTROL element size reports 1 -> a shorter payload would be read past its end.
static bool loadControlTooShort(uint8_t propertyId, const uint8_t* data, uint32_t length)
{
    return propertyId == PID_LOAD_STATE_CONTROL && length >= 1 && data[0] == LE_ADDITIONAL_LOAD_CONTROLS && length < 8;
}

BauSystemB::BauSystemB(Platform& platform): _memory(platform, _deviceObj),
     _appProgram(_memory),
    _platform(platform)
{
    _memory.addSaveRestore(&_appProgram);
}

void BauSystemB::readMemory()
{
    _memory.readMemory();
}

void BauSystemB::writeMemory()
{
    _memory.writeMemory();
}

Platform &BauSystemB::platform()
{
    return _platform;
}

ApplicationProgramObject &BauSystemB::parameters()
{
    return _appProgram;
}

DeviceObject &BauSystemB::deviceObject()
{
    return _deviceObj;
}

bool BauSystemB::securityModeEnabled()
{
    return false;
}

bool BauSystemB::memoryAccessPermitted(const SecurityControl& secCtrl, AccessType type)
{
    // All standard memory areas (address table, association table, group object table,
    // application program, parameters) have the Access Policy 3FF/0CC (AN193 2.2.4.6).
    if (isPermitted(Policy::Default, securityModeEnabled(), secCtrl, type))
        return true;

    println(type == AccessType::Write ? "Memory write denied by access policy" : "Memory read denied by access policy");
    return false;
}

bool BauSystemB::propertyAccessPermitted(InterfaceObject* obj, uint8_t propertyId, const SecurityControl& secCtrl, AccessType type)
{
    // Non-existing objects or properties are handled by the normal error handling
    if (obj == nullptr)
        return true;

    Property* prop = obj->property((PropertyID)propertyId);
    if (prop == nullptr)
        return true;

    if (isPermitted(prop->policy(), securityModeEnabled(), secCtrl, type))
        return true;

    print("Property access denied by access policy. PID: ");
    print(propertyId);
    println(type == AccessType::Write ? " (write)" : " (read)");
    return false;
}

uint8_t BauSystemB::checkmasterResetValidity(EraseCode eraseCode, uint8_t channel)
{
    static constexpr uint8_t successCode = 0x00;      // Where does this come from? It is the code for "success".
    static constexpr uint8_t invalidEraseCode = 0x02; // Where does this come from? It is the error code for "unspported erase code".

    switch (eraseCode)
    {
        case EraseCode::ConfirmedRestart: {
            println("Confirmed restart requested.");
            return successCode;
        }
        case EraseCode::ResetAP: {
            // TODO: increase download counter except for confirmed restart (PID_DOWNLOAD_COUNTER)
            println("ResetAP requested. Not implemented yet.");
            return successCode;
        }
        case EraseCode::ResetIA: {
            // TODO: increase download counter except for confirmed restart (PID_DOWNLOAD_COUNTER)
            println("ResetIA requested. Not implemented yet.");
            return successCode;
        }
        case EraseCode::ResetLinks: {
            // TODO: increase download counter except for confirmed restart (PID_DOWNLOAD_COUNTER)
            println("ResetLinks requested. Not implemented yet.");
            return successCode;
        }
        case EraseCode::ResetParam: {
            // TODO: increase download counter except for confirmed restart (PID_DOWNLOAD_COUNTER)
            println("ResetParam requested. Not implemented yet.");
            return successCode;
        }
        case EraseCode::FactoryReset: {
            // TODO: increase download counter except for confirmed restart (PID_DOWNLOAD_COUNTER)
            println("Factory reset requested. type: with IA");
            return successCode;
        }
        case EraseCode::FactoryResetWithoutIA: {
            // TODO: increase download counter except for confirmed restart (PID_DOWNLOAD_COUNTER)
            println("Factory reset requested. type: without IA");
            return successCode;
        }
        default: {
            print("Unhandled erase code: ");
            println(eraseCode, HEX);
            return invalidEraseCode;
        }
    }
}

void BauSystemB::deviceDescriptorReadIndication(Priority priority, HopCountType hopType, uint16_t asap, const SecurityControl &secCtrl, uint8_t descriptorType)
{
    // Access Policy for A_DeviceDescriptor_Read is 3FF/0CC (AN193 2.2.4.5). Without permission
    // the device does not answer with an error, but tells the tool that it has to use security:
    // - descriptor type 0: respond with type 0 and value FFFFh
    // - other descriptor types: respond with type 3Fh (error) without data
    if (!isPermitted(Policy::Default, securityModeEnabled(), secCtrl, AccessType::Read))
    {
        println("DeviceDescriptorRead denied by access policy");
        uint8_t data[2] = {0xFF, 0xFF};
        applicationLayer().deviceDescriptorReadResponse(AckRequested, priority, hopType, asap, secCtrl, descriptorType == 0 ? 0 : 0x3f, data);
        return;
    }

    if (descriptorType != 0)
        descriptorType = 0x3f;

    uint8_t data[2];
    pushWord(_deviceObj.maskVersion(), data);
    applicationLayer().deviceDescriptorReadResponse(AckRequested, priority, hopType, asap, secCtrl, descriptorType, data);
}
void BauSystemB::memoryRouterWriteIndication(Priority priority, HopCountType hopType, uint16_t asap, const SecurityControl &secCtrl, uint8_t number,
                                             uint16_t memoryAddress, uint8_t *data)
{
    print("Writing memory at: ");
    print(memoryAddress, HEX);
    print(" length: ");
    print(number);
    print(" data: ");
    printHex("=>", data, number);
    _memory.writeMemory(memoryAddress, number, data);
    if (_deviceObj.verifyMode())
    {
        print("Sending Read indication");
        memoryRouterReadIndication(priority, hopType, asap, secCtrl, number, memoryAddress, data);
    }
}

void BauSystemB::memoryRouterReadIndication(Priority priority, HopCountType hopType, uint16_t asap, const SecurityControl &secCtrl, uint8_t number,
                                            uint16_t memoryAddress, uint8_t *data)
{
    applicationLayer().memoryRouterReadResponse(AckRequested, priority, hopType, asap, secCtrl, number, memoryAddress, data);
}

void BauSystemB::memoryRoutingTableReadIndication(Priority priority, HopCountType hopType, uint16_t asap, const SecurityControl &secCtrl, uint8_t number, uint16_t memoryAddress, uint8_t *data)
{
    applicationLayer().memoryRoutingTableReadResponse(AckRequested, priority, hopType, asap, secCtrl, number, memoryAddress, data);
}
void BauSystemB::memoryRoutingTableReadIndication(Priority priority, HopCountType hopType, uint16_t asap, const SecurityControl &secCtrl, uint8_t number, uint16_t memoryAddress)
{
    memoryRoutingTableReadIndication(priority, hopType, asap, secCtrl, number, memoryAddress, _memory.toAbsolute(memoryAddress));
}

void BauSystemB::memoryRoutingTableWriteIndication(Priority priority, HopCountType hopType, uint16_t asap, const SecurityControl &secCtrl, uint8_t number, uint16_t memoryAddress, uint8_t *data)
{
    print("Writing memory at: ");
    print(memoryAddress, HEX);
    print(" length: ");
    print(number);
    print(" data: ");
    printHex("=>", data, number);
    _memory.writeMemory(memoryAddress, number, data);
    if (_deviceObj.verifyMode())
        memoryRoutingTableReadIndication(priority, hopType, asap, secCtrl, number, memoryAddress, data);
}

void BauSystemB::memoryWriteIndication(Priority priority, HopCountType hopType, uint16_t asap, const SecurityControl &secCtrl, uint8_t number,
                                       uint16_t memoryAddress, uint8_t *data)
{
    if (memoryAccessPermitted(secCtrl, AccessType::Write))
        _memory.writeMemory(memoryAddress, number, data);
    if (_deviceObj.verifyMode())
        memoryReadIndication(priority, hopType, asap, secCtrl, number, memoryAddress, data);
}

void BauSystemB::memoryReadIndication(Priority priority, HopCountType hopType, uint16_t asap, const SecurityControl &secCtrl, uint8_t number,
                                      uint16_t memoryAddress, uint8_t *data)
{
    if (!memoryAccessPermitted(secCtrl, AccessType::Read))
        number = 0; // standard error handling: response without data
    applicationLayer().memoryReadResponse(AckRequested, priority, hopType, asap, secCtrl, number, memoryAddress, data);
}

void BauSystemB::memoryReadIndication(Priority priority, HopCountType hopType, uint16_t asap, const SecurityControl &secCtrl, uint8_t number,
                                      uint16_t memoryAddress)
{
    memoryReadIndication(priority, hopType, asap, secCtrl, number, memoryAddress, _memory.toAbsolute(memoryAddress));
}

void BauSystemB::memoryExtWriteIndication(Priority priority, HopCountType hopType, uint16_t asap, const SecurityControl &secCtrl, uint8_t number, uint32_t memoryAddress, uint8_t *data)
{
    if (!memoryAccessPermitted(secCtrl, AccessType::Write))
    {
        applicationLayer().memoryExtWriteResponse(AckRequested, priority, hopType, asap, secCtrl, ReturnCodes::AccessDenied, number, memoryAddress, _memory.toAbsolute(memoryAddress));
        return;
    }

    _memory.writeMemory(memoryAddress, number, data);

    applicationLayer().memoryExtWriteResponse(AckRequested, priority, hopType, asap, secCtrl, ReturnCodes::Success, number, memoryAddress, _memory.toAbsolute(memoryAddress));
}

void BauSystemB::memoryExtReadIndication(Priority priority, HopCountType hopType, uint16_t asap, const SecurityControl &secCtrl, uint8_t number, uint32_t memoryAddress)
{
    if (!memoryAccessPermitted(secCtrl, AccessType::Read))
    {
        applicationLayer().memoryExtReadResponse(AckRequested, priority, hopType, asap, secCtrl, ReturnCodes::AccessDenied, 0, memoryAddress, _memory.toAbsolute(memoryAddress));
        return;
    }

    applicationLayer().memoryExtReadResponse(AckRequested, priority, hopType, asap, secCtrl, ReturnCodes::Success, number, memoryAddress, _memory.toAbsolute(memoryAddress));
}

void BauSystemB::doMasterReset(EraseCode eraseCode, uint8_t channel)
{
    _deviceObj.masterReset(eraseCode, channel);
    _appProgram.masterReset(eraseCode, channel);
}

void BauSystemB::restartRequestIndication(Priority priority, HopCountType hopType, uint16_t asap, const SecurityControl &secCtrl, RestartType restartType, EraseCode eraseCode, uint8_t channel)
{
    // Access Policy for A_Restart is defined per restart type and erase code (AN193 2.2.4.3)
    if (!isPermitted(restartPolicy(restartType, eraseCode), securityModeEnabled(), secCtrl, AccessType::Write))
    {
        println("Restart denied by access policy");
        // A basic restart has no response; a master reset is answered with "access denied"
        if (restartType == RestartType::MasterReset)
            applicationLayer().restartResponse(AckRequested, priority, hopType, asap, secCtrl, kRestartErrorAccessDenied, 0);
        return;
    }

    if (restartType == RestartType::BasicRestart)
    {
        println("Basic restart requested");
        if (_beforeRestart != 0)
            _beforeRestart();
    }
    else if (restartType == RestartType::MasterReset)
    {
        uint8_t errorCode = checkmasterResetValidity(eraseCode, channel);
        // We send the restart response now before actually applying the reset values
        // Processing time is kRestartProcessTime (example 3 seconds) that we require for the applying the master reset with restart
        if (_beforeRestart != 0)
            _beforeRestart();
        applicationLayer().restartResponse(AckRequested, priority, hopType, asap, secCtrl, errorCode, (errorCode == 0) ? kRestartProcessTime : 0);

        // The reset itself is done in processPendingRestart(): until the restart the application still uses its
        // parameters and the confirmation of the response has to be decoded with the current tool key.
        _pendingEraseCode = eraseCode;
        _pendingEraseChannel = channel;
    }
    else
    {
        // Cannot happen as restartType is just one bit
        println("Unhandled restart type.");
        _platform.fatalError();
    }

    // Do not restart here: the TL ack and the A_Restart_Response were only queued so far. Restarting
    // immediately (e.g. ESP.restart() on ESP32) drops them and the tool never gets a response.
    // The restart is done in processPendingRestart() once the frames had time to be sent.
    _restartPending = true;
    _restartPendingSince = millis();
}

void BauSystemB::processPendingRestart()
{
    if (!_restartPending)
        return;

    if (millis() - _restartPendingSince < kRestartDeferTime)
        return;

    _restartPending = false;

    const bool factoryReset = isFactoryReset(_pendingEraseCode);
    if (_pendingEraseCode != EraseCode::Void)
    {
        doMasterReset(_pendingEraseCode, _pendingEraseChannel);
        _pendingEraseCode = EraseCode::Void;
    }

    // Flush the EEPROM before resetting
    _memory.writeMemory(factoryReset);
    _platform.restart();
}

void BauSystemB::authorizeIndication(Priority priority, HopCountType hopType, uint16_t asap, const SecurityControl &secCtrl, uint32_t key)
{
    applicationLayer().authorizeResponse(AckRequested, priority, hopType, asap, secCtrl, 0);
}

void BauSystemB::userMemoryReadIndication(Priority priority, HopCountType hopType, uint16_t asap, const SecurityControl &secCtrl, uint8_t number, uint32_t memoryAddress)
{
    if (!memoryAccessPermitted(secCtrl, AccessType::Read))
        number = 0; // standard error handling: response without data
    applicationLayer().userMemoryReadResponse(AckRequested, priority, hopType, asap, secCtrl, number, memoryAddress,
                                              _memory.toAbsolute(memoryAddress));
}

void BauSystemB::userMemoryWriteIndication(Priority priority, HopCountType hopType, uint16_t asap, const SecurityControl &secCtrl, uint8_t number, uint32_t memoryAddress, uint8_t *data)
{
    if (memoryAccessPermitted(secCtrl, AccessType::Write))
        _memory.writeMemory(memoryAddress, number, data);

    if (_deviceObj.verifyMode())
        userMemoryReadIndication(priority, hopType, asap, secCtrl, number, memoryAddress);
}

void BauSystemB::propertyDescriptionReadIndication(Priority priority, HopCountType hopType, uint16_t asap, const SecurityControl &secCtrl, uint8_t objectIndex,
                                                   uint8_t propertyId, uint8_t propertyIndex)
{
    uint8_t pid = propertyId;
    bool writeEnable = false;
    uint8_t type = 0;
    uint16_t numberOfElements = 0;
    uint8_t access = 0;
    InterfaceObject *obj = getInterfaceObject(objectIndex);
    if (obj)
        obj->readPropertyDescription(pid, propertyIndex, writeEnable, type, numberOfElements, access);

    applicationLayer().propertyDescriptionReadResponse(AckRequested, priority, hopType, asap, secCtrl, objectIndex, pid, propertyIndex,
                                                       writeEnable, type, numberOfElements, access);
}

void BauSystemB::propertyExtDescriptionReadIndication(Priority priority, HopCountType hopType, uint16_t asap, const SecurityControl &secCtrl,
    uint16_t objectType, uint16_t objectInstance, uint16_t propertyId, uint8_t descriptionType, uint16_t propertyIndex)
{
    uint8_t pid = propertyId;
    uint8_t pidx = propertyIndex;
    if(propertyId > 0xFF || propertyIndex > 0xFF)
    {
        println("BauSystemB::propertyExtDescriptionReadIndication: propertyId or Idx > 256 are not supported");
        return;
    }
    if(descriptionType != 0)
    {
        println("BauSystemB::propertyExtDescriptionReadIndication: only descriptionType 0 supported");
        return;
    }
    bool writeEnable = false;
    uint8_t type = 0;
    uint16_t numberOfElements = 0;
    uint8_t access = 0;
    InterfaceObject* obj = getInterfaceObject((ObjectType)objectType, objectInstance);
    if (obj)
        obj->readPropertyDescription(pid, pidx, writeEnable, type, numberOfElements, access);

    // Answer with the PID and index readPropertyDescription() resolved, as the non-extended handler does:
    // echoing the request reported PID 0 for a read by index.
    applicationLayer().propertyExtDescriptionReadResponse(AckRequested, priority, hopType, asap, secCtrl, objectType, objectInstance, pid, pidx,
        descriptionType, writeEnable, type, numberOfElements, access);
}

void BauSystemB::propertyValueWriteIndication(Priority priority, HopCountType hopType, uint16_t asap, const SecurityControl &secCtrl, uint8_t objectIndex,
                                              uint8_t propertyId, uint8_t numberOfElements, uint16_t startIndex, uint8_t *data, uint8_t length)
{
    InterfaceObject *obj = getInterfaceObject(objectIndex);
    if (obj && propertyAccessPermitted(obj, propertyId, secCtrl, AccessType::Write))
    {
        Property *prop = obj->property((PropertyID)propertyId);
        if (propertyWriteFits(prop, propertyId, startIndex, numberOfElements, data, length))
            obj->writeProperty((PropertyID)propertyId, startIndex, data, numberOfElements);
    }
    // Read back. If reading is not permitted (e.g. PID_TOOL_KEY, 008/008), the response contains no data (AN193 2.2.2).
    propertyValueReadIndication(priority, hopType, asap, secCtrl, objectIndex, propertyId, numberOfElements, startIndex);
}

void BauSystemB::propertyValueExtWriteIndication(Priority priority, HopCountType hopType, uint16_t asap, const SecurityControl &secCtrl, ObjectType objectType, uint8_t objectInstance,
                                                 uint8_t propertyId, uint8_t numberOfElements, uint16_t startIndex, uint8_t *data, uint8_t length, bool confirmed)
{
    uint8_t returnCode = ReturnCodes::Success;

    InterfaceObject *obj = getInterfaceObject(objectType, objectInstance);
    if (!obj)
        returnCode = ReturnCodes::AddressVoid;
    else if (!propertyAccessPermitted(obj, propertyId, secCtrl, AccessType::Write))
        returnCode = ReturnCodes::AccessDenied;
    else
    {
        Property *prop = obj->property((PropertyID)propertyId);
        if (prop == nullptr)
            returnCode = ReturnCodes::AddressVoid;
        else if (!propertyWriteFits(prop, propertyId, startIndex, numberOfElements, data, length))
            returnCode = ReturnCodes::DataOverflow;
        else
        {
            // writeProperty() sets numberOfElements to the number of written elements, 0 if the write was rejected
            const uint16_t endIndex = startIndex + numberOfElements;
            obj->writeProperty((PropertyID)propertyId, startIndex, data, numberOfElements);
            if (numberOfElements == 0)
            {
                if (endIndex > prop->MaxElements() + 1)
                    returnCode = ReturnCodes::DataOverflow;
                else if (startIndex > 0 && endIndex > startIndex && prop->isDataProperty())
                    returnCode = ReturnCodes::MemoryError; // not enough memory for the elements
                else
                    returnCode = ReturnCodes::DataVoid;
            }
        }
    }

    if (confirmed)
    {
        applicationLayer().propertyValueExtWriteConResponse(AckRequested, priority, hopType, asap, secCtrl, objectType, objectInstance, propertyId, numberOfElements, startIndex, returnCode);
    }
}

void BauSystemB::propertyValueReadIndication(Priority priority, HopCountType hopType, uint16_t asap, const SecurityControl &secCtrl, uint8_t objectIndex,
                                             uint8_t propertyId, uint8_t numberOfElements, uint16_t startIndex)
{
    uint8_t size = 0;
    uint8_t elementCount = numberOfElements;
#ifdef LOG_KNX_PROP
    print("propertyValueReadIndication: ObjIdx ");
    print(objectIndex);
    print(" propId ");
    print(propertyId);
    print(" num ");
    print(numberOfElements);
    print(" start ");
    print(startIndex);
#endif

    InterfaceObject* obj = getInterfaceObject(objectIndex);
    if (obj && !propertyAccessPermitted(obj, propertyId, secCtrl, AccessType::Read))
        obj = nullptr; // standard error handling: response with nr_of_elem = 0
    if (obj)
    {
        uint8_t elementSize = obj->propertySize((PropertyID)propertyId);
        if (startIndex > 0)
        {
            // Computed in 16 bit: in 8 bit the product wrapped, sized the stack array too small and
            // readProperty() wrote past it. A value that does not fit the response is answered with zero
            // elements and no data (03_03_07 3.4.4.1 p.63).
            uint16_t total = (uint16_t)elementSize * numberOfElements;
            if (total > kPropertyValueReadMax)
            {
                elementCount = 0;
                total = 0;
            }
            size = (uint8_t)total;
        }
        else
            size = sizeof(uint16_t); // size of property array entry 0 which contains the current number of elements
    }
    else
        elementCount = 0;

    uint8_t data[size > 0 ? size : 1]; // a zero-length array is undefined
    if(obj)
        obj->readProperty((PropertyID)propertyId, startIndex, elementCount, data);

    if (elementCount == 0)
        size = 0;

    applicationLayer().propertyValueReadResponse(AckRequested, priority, hopType, asap, secCtrl, objectIndex, propertyId, elementCount,
                                                 startIndex, data, size);
}

void BauSystemB::propertyValueExtReadIndication(Priority priority, HopCountType hopType, uint16_t asap, const SecurityControl &secCtrl, ObjectType objectType, uint8_t objectInstance,
                                                uint8_t propertyId, uint8_t numberOfElements, uint16_t startIndex)
{
    uint8_t returnCode = ReturnCodes::Success;
    uint8_t size = 0;
    uint8_t elementCount = numberOfElements;

    // Reading the current number of elements is always answered with nr_of_elem = 1 (03_03_07 A_PropertyExtValue_Read)
    if (startIndex == 0 && elementCount > 1)
        elementCount = 1;

    InterfaceObject *obj = getInterfaceObject(objectType, objectInstance);
    if (!obj || !obj->property((PropertyID)propertyId))
        returnCode = ReturnCodes::AddressVoid;
    else if (!propertyAccessPermitted(obj, propertyId, secCtrl, AccessType::Read))
        returnCode = ReturnCodes::AccessDenied;
    else if (startIndex > 0)
    {
        // Computed in 16 bit: in 8 bit the product wrapped, sized the stack array too small and
        // readProperty() wrote past it.
        const uint16_t total = (uint16_t)obj->propertySize((PropertyID)propertyId) * numberOfElements;
        if (total > kPropertyValueExtReadMax)
            returnCode = ReturnCodes::ExceedsMaxApduLength;
        else
            size = (uint8_t)total;
    }
    else
        size = sizeof(uint16_t); // size of property array entry 0 which contains the current number of elements

    uint8_t data[size > 0 ? size : 1]; // at least one octet for the return code
    if (returnCode == ReturnCodes::Success)
    {
        obj->readProperty((PropertyID)propertyId, startIndex, elementCount, data);
        if (elementCount == 0) // the requested elements do not exist
            returnCode = ReturnCodes::AddressVoid;
    }

    // Negative response: nr_of_elem = 0 and the data field contains the return code (03_03_07 A_PropertyExtValue_Read)
    if (returnCode != ReturnCodes::Success)
    {
        elementCount = 0;
        data[0] = returnCode;
        size = 1;
    }

    applicationLayer().propertyValueExtReadResponse(AckRequested, priority, hopType, asap, secCtrl, objectType, objectInstance, propertyId, elementCount,
                                                    startIndex, data, size);
}

void BauSystemB::functionPropertyCommandIndication(Priority priority, HopCountType hopType, uint16_t asap, const SecurityControl &secCtrl, uint8_t objectIndex,
                                                   uint8_t propertyId, uint8_t *data, uint8_t length)
{
    uint8_t resultData[kFunctionPropertyResultBufferMaxSize];
    uint8_t resultLength = sizeof(resultData); // tell the callee the maximum size of the buffer

    bool handled = false;

    InterfaceObject *obj = getInterfaceObject(objectIndex);
    Property *prop = obj ? obj->property((PropertyID)propertyId) : nullptr;
    if (prop)
    {
        if (prop->Type() == PDT_FUNCTION)
        {
            if (propertyAccessPermitted(obj, propertyId, secCtrl, AccessType::Write))
                obj->command((PropertyID)propertyId, data, length, resultData, resultLength);
            else
            {
                resultData[0] = ReturnCodes::AccessDenied;
                resultLength = 1;
            }
            handled = true;
        }
        else
        {
            if (_functionProperty != 0)
                if (_functionProperty(objectIndex, propertyId, length, data, resultData, resultLength))
                    handled = true;
        }
    }
    else
    {
        if (_functionProperty != 0)
            if (_functionProperty(objectIndex, propertyId, length, data, resultData, resultLength))
                handled = true;
    }

    // only return a value it was handled by a property or function
    if (handled)
        applicationLayer().functionPropertyStateResponse(AckRequested, priority, hopType, asap, secCtrl, objectIndex, propertyId, resultData, resultLength);
}

void BauSystemB::functionPropertyStateIndication(Priority priority, HopCountType hopType, uint16_t asap, const SecurityControl &secCtrl, uint8_t objectIndex,
                                                 uint8_t propertyId, uint8_t *data, uint8_t length)
{
    uint8_t resultData[kFunctionPropertyResultBufferMaxSize];
    uint8_t resultLength = sizeof(resultData); // tell the callee the maximum size of the buffer

    bool handled = false;

    InterfaceObject *obj = getInterfaceObject(objectIndex);
    Property *prop = obj ? obj->property((PropertyID)propertyId) : nullptr;
    if (prop)
    {
        if (prop->Type() == PDT_FUNCTION)
        {
            if (propertyAccessPermitted(obj, propertyId, secCtrl, AccessType::Read))
                obj->state((PropertyID)propertyId, data, length, resultData, resultLength);
            else
            {
                resultData[0] = ReturnCodes::AccessDenied;
                resultLength = 1;
            }
            handled = true;
        }
        else
        {
            if (_functionPropertyState != 0)
                if (_functionPropertyState(objectIndex, propertyId, length, data, resultData, resultLength))
                    handled = true;
        }
    }
    else
    {
        if (_functionPropertyState != 0)
            if (_functionPropertyState(objectIndex, propertyId, length, data, resultData, resultLength))
                handled = true;
    }

    // only return a value it was handled by a property or function
    if (handled)
        applicationLayer().functionPropertyStateResponse(AckRequested, priority, hopType, asap, secCtrl, objectIndex, propertyId, resultData, resultLength);
}

void BauSystemB::functionPropertyExtCommandIndication(Priority priority, HopCountType hopType, uint16_t asap, const SecurityControl &secCtrl, ObjectType objectType, uint8_t objectInstance,
                                                      uint8_t propertyId, uint8_t *data, uint8_t length)
{
    uint8_t resultData[kFunctionPropertyResultBufferMaxSize];
    uint8_t resultLength = 1; // we always have to include the return code at least

    InterfaceObject *obj = getInterfaceObject(objectType, objectInstance);
    Property *prop = obj ? obj->property((PropertyID)propertyId) : nullptr;
    if (prop)
    {
        PropertyDataType propType = prop->Type();

        if (!propertyAccessPermitted(obj, propertyId, secCtrl, AccessType::Write))
        {
            resultData[0] = ReturnCodes::AccessDenied;
            resultLength = 1;
        }
        else if (propType == PDT_FUNCTION)
        {
            // The first byte is reserved and 0 for PDT_FUNCTION
            if (length == 0 || data[0] != 0x00)
            {
                resultData[0] = ReturnCodes::DataVoid;
            }
            else
            {
                resultLength = sizeof(resultData); // tell the callee the maximum size of the buffer
                obj->command((PropertyID)propertyId, data, length, resultData, resultLength);
                // resultLength was modified by the callee
            }
        }
        else if (propType == PDT_CONTROL)
        {
            uint8_t count = 1;
            // write the event
            obj->writeProperty((PropertyID)propertyId, 1, data, count);
            if (count == 1)
            {
                // Read the current state (one byte only) for the response
                obj->readProperty((PropertyID)propertyId, 1, count, &resultData[1]);
                resultLength = count ? 2 : 1;
                resultData[0] = count ? ReturnCodes::Success : ReturnCodes::DataVoid;
            }
            else
            {
                resultData[0] = ReturnCodes::AddressVoid;
            }
        }
        else
        {
            resultData[0] = ReturnCodes::DataTypeConflict;
        }
    }
    else
    {
        // the object or the property does not exist
        resultData[0] = ReturnCodes::AddressVoid;
    }

    applicationLayer().functionPropertyExtStateResponse(AckRequested, priority, hopType, asap, secCtrl, objectType, objectInstance, propertyId, resultData, resultLength);
}

void BauSystemB::functionPropertyExtStateIndication(Priority priority, HopCountType hopType, uint16_t asap, const SecurityControl &secCtrl, ObjectType objectType, uint8_t objectInstance,
                                                    uint8_t propertyId, uint8_t *data, uint8_t length)
{
    uint8_t resultData[kFunctionPropertyResultBufferMaxSize];
    uint8_t resultLength = 1; // we always have to include the return code at least

    InterfaceObject *obj = getInterfaceObject(objectType, objectInstance);
    Property *prop = obj ? obj->property((PropertyID)propertyId) : nullptr;
    if (prop)
    {
        PropertyDataType propType = prop->Type();

        if (!propertyAccessPermitted(obj, propertyId, secCtrl, AccessType::Read))
        {
            resultData[0] = ReturnCodes::AccessDenied;
            resultLength = 1;
        }
        else if (propType == PDT_FUNCTION)
        {
            // The first byte is reserved and 0 for PDT_FUNCTION
            if (length == 0 || data[0] != 0x00)
            {
                resultData[0] = ReturnCodes::DataVoid;
            }
            else
            {
                resultLength = sizeof(resultData); // tell the callee the maximum size of the buffer
                obj->state((PropertyID)propertyId, data, length, resultData, resultLength);
                // resultLength was modified by the callee
            }
        }
        else if (propType == PDT_CONTROL)
        {
            uint8_t count = 1;
            // Read the current state (one byte only) for the response
            obj->readProperty((PropertyID)propertyId, 1, count, &resultData[1]);
            resultLength = count ? 2 : 1;
            resultData[0] = count ? ReturnCodes::Success : ReturnCodes::DataVoid;
        }
        else
        {
            resultData[0] = ReturnCodes::DataTypeConflict;
        }
    }
    else
    {
        // the object or the property does not exist
        resultData[0] = ReturnCodes::AddressVoid;
    }

    applicationLayer().functionPropertyExtStateResponse(AckRequested, priority, hopType, asap, secCtrl, objectType, objectInstance, propertyId, resultData, resultLength);
}

void BauSystemB::individualAddressReadIndication(HopCountType hopType, const SecurityControl &secCtrl)
{
    if (_deviceObj.progMode())
        applicationLayer().individualAddressReadResponse(AckRequested, hopType, secCtrl);
}

void BauSystemB::individualAddressWriteIndication(HopCountType hopType, const SecurityControl &secCtrl, uint16_t newaddress)
{
    // Access Policy for A_IndividualAddress_Write is 3FF/00C (AN193 2.2.3), checked at service level:
    // without permission the telegram is silently discarded.
    if (!isPermitted(Policy::ToolOnSec, securityModeEnabled(), secCtrl, AccessType::Write))
    {
        println("IndividualAddressWrite denied by access policy");
        return;
    }

    if (_deviceObj.progMode())
        _deviceObj.individualAddress(newaddress);
}

void BauSystemB::individualAddressSerialNumberWriteIndication(Priority priority, HopCountType hopType, const SecurityControl &secCtrl, uint16_t newIndividualAddress,
                                                              uint8_t *knxSerialNumber)
{
    // Access Policy for A_IndividualAddress_SerialNumber_Write is 3FF/00C (AN193 2.2.3), checked at service level:
    // without permission the telegram is silently discarded.
    if (!isPermitted(Policy::ToolOnSec, securityModeEnabled(), secCtrl, AccessType::Write))
    {
        println("IndividualAddressSerialNumberWrite denied by access policy");
        return;
    }

    // If the received serial number matches our serial number
    // then store the received new individual address in the device object
    if (!memcmp(knxSerialNumber, _deviceObj.propertyData(PID_SERIAL_NUMBER), 6))
        _deviceObj.individualAddress(newIndividualAddress);
}

void BauSystemB::individualAddressSerialNumberReadIndication(Priority priority, HopCountType hopType, const SecurityControl &secCtrl, uint8_t *knxSerialNumber)
{
    // If the received serial number matches our serial number
    // then send a response with the serial number. The domain address is set to 0 for closed media.
    // An open medium BAU has to override this method and provide a proper domain address.
    if (!memcmp(knxSerialNumber, _deviceObj.propertyData(PID_SERIAL_NUMBER), 6))
    {
        uint8_t emptyDomainAddress[2] = {0x00};
        applicationLayer().IndividualAddressSerialNumberReadResponse(priority, hopType, secCtrl, emptyDomainAddress, knxSerialNumber);
    }
}

void BauSystemB::addSaveRestore(SaveRestore *obj)
{
    _memory.addSaveRestore(obj);
}

bool BauSystemB::restartRequest(uint16_t asap, const SecurityControl secCtrl)
{
    if (applicationLayer().isConnected())
        return false;
    _restartState = Connecting; // order important, has to be set BEFORE connectRequest
    _restartSecurity = secCtrl;
    applicationLayer().connectRequest(asap, SystemPriority);
    applicationLayer().deviceDescriptorReadRequest(AckRequested, SystemPriority, NetworkLayerParameter, asap, secCtrl, 0);
    return true;
}

void BauSystemB::connectConfirm(uint16_t tsap)
{
    if (_restartState == Connecting)
    {
        /* restart connection is confirmed, go to the next state */
        _restartState = Connected;
        _restartDelay = millis();
    }
    else
    {
        _restartState = Idle;
    }
}

void BauSystemB::nextRestartState()
{
    processPendingRestart();

    switch (_restartState)
    {
        case Idle:
            /* inactive state, do nothing */
            break;
        case Connecting:
            /* wait for connection, we do nothing here */
            break;
        case Connected:
            /* connection confirmed, we send restartRequest, but we wait a moment (sending ACK etc)... */
            if (millis() - _restartDelay > 30)
            {
                applicationLayer().restartRequest(AckRequested, SystemPriority, NetworkLayerParameter, _restartSecurity);
                _restartState = Restarted;
                _restartDelay = millis();
            }
            break;
        case Restarted:
            /* restart is finished, we send a disconnect */
            if (millis() - _restartDelay > 30)
            {
                applicationLayer().disconnectRequest(SystemPriority);
                _restartState = Idle;
            }
        default:
            break;
    }
}

void BauSystemB::systemNetworkParameterReadIndication(Priority priority, HopCountType hopType, const SecurityControl &secCtrl, uint16_t objectType,
                                                      uint16_t propertyId, uint8_t *testInfo, uint16_t testInfoLength)
{
    uint8_t operand;

    popByte(operand, testInfo + 1); // First byte (+ 0) contains only 4 reserved bits (0)

    // See KNX spec. 3.5.2 p.33 (Management Procedures: Procedures with A_SystemNetworkParameter_Read)
    switch ((NmReadSerialNumberType)operand)
    {
        case NM_Read_SerialNumber_By_ProgrammingMode: // NM_Read_SerialNumber_By_ProgrammingMode
            // Only send a reply if programming mode is on
            if (_deviceObj.progMode() && (objectType == OT_DEVICE) && (propertyId == PID_SERIAL_NUMBER))
            {
                // Send reply. testResult data is KNX serial number
                applicationLayer().systemNetworkParameterReadResponse(priority, hopType, secCtrl, objectType, propertyId,
                                                                      testInfo, testInfoLength, (uint8_t *)_deviceObj.propertyData(PID_SERIAL_NUMBER), 6);
            }
            break;

        case NM_Read_SerialNumber_By_ExFactoryState: // NM_Read_SerialNumber_By_ExFactoryState
            break;

        case NM_Read_SerialNumber_By_PowerReset: // NM_Read_SerialNumber_By_PowerReset
            break;

        case NM_Read_SerialNumber_By_ManufacturerSpecific: // Manufacturer specific use of A_SystemNetworkParameter_Read
            break;
    }
}

void BauSystemB::systemNetworkParameterReadLocalConfirm(Priority priority, HopCountType hopType, const SecurityControl &secCtrl, uint16_t objectType,
                                                        uint16_t propertyId, uint8_t *testInfo, uint16_t testInfoLength, bool status)
{
}

void BauSystemB::propertyValueRead(ObjectType objectType, uint8_t objectInstance, uint8_t propertyId,
                                   uint8_t &numberOfElements, uint16_t startIndex,
                                   uint8_t **data, uint32_t &length)
{
    uint32_t size = 0;
    uint8_t elementCount = numberOfElements;

    InterfaceObject *obj = getInterfaceObject(objectType, objectInstance);

    if (obj)
    {
        uint8_t elementSize = obj->propertySize((PropertyID)propertyId);
        if (startIndex > 0)
            size = elementSize * numberOfElements;
        else
            size = sizeof(uint16_t); // size of property array entry 0 which contains the current number of elements
        *data = new uint8_t[size];
        obj->readProperty((PropertyID)propertyId, startIndex, elementCount, *data);
    }
    else
    {
        elementCount = 0;
        *data = nullptr;
    }

    numberOfElements = elementCount;
    length = size;
}

void BauSystemB::propertyValueWrite(ObjectType objectType, uint8_t objectInstance, uint8_t propertyId,
                                    uint8_t &numberOfElements, uint16_t startIndex,
                                    uint8_t *data, uint32_t length)
{
    InterfaceObject *obj = getInterfaceObject(objectType, objectInstance);
    if (obj)
        obj->writeProperty((PropertyID)propertyId, startIndex, data, numberOfElements);
    else
        numberOfElements = 0;
}

bool BauSystemB::propertyWriteFits(const Property* prop, uint8_t propertyId, uint16_t startIndex, uint8_t numberOfElements,
                                   const uint8_t* data, uint32_t length)
{
    return !loadControlTooShort(propertyId, data, length) && (prop == nullptr || propertyPayloadFits(prop, startIndex, numberOfElements, length));
}

Property* BauSystemB::property(ObjectType objectType, uint8_t objectInstance, uint8_t propertyId)
{
    InterfaceObject* obj = getInterfaceObject(objectType, objectInstance);
    return obj ? obj->property((PropertyID)propertyId) : nullptr;
}

Memory& BauSystemB::memory()
{
    return _memory;
}

void BauSystemB::versionCheckCallback(VersionCheckCallback func)
{
    _memory.versionCheckCallback(func);
}

VersionCheckCallback BauSystemB::versionCheckCallback()
{
    return _memory.versionCheckCallback();
}

void BauSystemB::beforeRestartCallback(BeforeRestartCallback func)
{
    _beforeRestart = func;
}

BeforeRestartCallback BauSystemB::beforeRestartCallback()
{
    return _beforeRestart;
}

void BauSystemB::functionPropertyCallback(FunctionPropertyCallback func)
{
    _functionProperty = func;
}

FunctionPropertyCallback BauSystemB::functionPropertyCallback()
{
    return _functionProperty;
}
void BauSystemB::functionPropertyStateCallback(FunctionPropertyCallback func)
{
    _functionPropertyState = func;
}

FunctionPropertyCallback BauSystemB::functionPropertyStateCallback()
{
    return _functionPropertyState;
}