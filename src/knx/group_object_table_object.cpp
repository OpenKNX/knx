#include <cstring>

#include "group_object_table_object.h"
#include "group_object.h"
#include "bits.h"
#include "data_property.h"

GroupObjectTableObject::GroupObjectTableObject(Memory& memory)
    : TableObject(memory)
{
    Property* properties[]
    {
        new DataProperty(PID_OBJECT_TYPE, false, PDT_UNSIGNED_INT, 1, ReadLv3 | WriteLv0, (uint16_t)OT_GRP_OBJ_TABLE)
    };
    TableObject::initializeProperties(sizeof(properties), properties);
}

GroupObjectTableObject::~GroupObjectTableObject()
{
    freeGroupObjects();
}

uint16_t GroupObjectTableObject::entryCount()
{
    if (loadState() != LS_LOADED)
        return 0;

    return ntohs(_tableData[0]);
}

GroupObject& GroupObjectTableObject::get(uint16_t asap)
{
    return _groupObjects[asap - 1];
}

const uint8_t* GroupObjectTableObject::restore(const uint8_t* buffer)
{
    buffer = TableObject::restore(buffer);

    _tableData = (uint16_t*)data();
    initGroupObjects();

    return buffer;
}

GroupObject& GroupObjectTableObject::nextUpdatedObject(bool& valid)
{
    static uint16_t startIdx = 1;

    uint16_t objCount = entryCount();

    for (uint16_t asap = startIdx; asap <= objCount; asap++)
    {
        GroupObject& go = get(asap);

        if (go.commFlag() == Updated)
        {
            go.commFlag(Ok);
            startIdx = asap + 1;
            valid = true;
            return go;
        }
    }

    startIdx = 1;
    valid = false;
    return get(1);
}

void GroupObjectTableObject::groupObjects(GroupObject * objs, uint16_t size)
{
    freeGroupObjects();
    _groupObjects = objs;
    _groupObjectCount = size;
    initGroupObjects();
}

void GroupObjectTableObject::beforeStateChange(LoadState& newState)
{
    TableObject::beforeStateChange(newState);
    if (newState != LS_LOADED)
        return;

    _tableData = (uint16_t*)data();

    if (!initGroupObjects())
    {
        newState = LS_ERROR;
        TableObject::errorCode(E_SOFTWARE_FAULT);
    }
}

// Size of a value in the common block. Larger values are aligned, as they were with separate blocks.
static size_t commonValueSize(size_t dataLength, size_t sizeInMemory)
{
    // sizeInMemory() is 0 for objects with 2 to 7 bits, but they use one byte
    const size_t size = dataLength > sizeInMemory ? dataLength : sizeInMemory;
    return size > 1 ? (size + 3) & ~(size_t)3 : 1;
}

bool GroupObjectTableObject::isCommonValue(const uint8_t* data) const
{
    return _values != nullptr && data >= _values && data < _values + _valuesSize;
}

bool GroupObjectTableObject::initGroupObjects()
{
    if (!_tableData)
        return false;
    
    freeGroupObjects();

    uint16_t goCount = ntohs(_tableData[0]);
    
    _groupObjects = new GroupObject[goCount];
    _groupObjectCount = goCount;

    GroupObject::_table = this;

    // the values with 4 byte alignment first, then the single bytes
    size_t alignedSize = 0;
    size_t byteCount = 0;
    for (uint16_t asap = 1; asap <= goCount; asap++)
    {
        GroupObject& go = _groupObjects[asap - 1];
        go._asap = asap;
        go._dataLength = go.goSize();

        const size_t size = commonValueSize(go._dataLength, go.sizeInMemory());
        if (size > 1)
            alignedSize += size;
        else
            byteCount++;
    }

    _valuesSize = alignedSize + byteCount;
    _values = new uint8_t[_valuesSize];
    memset(_values, 0, _valuesSize);

    uint8_t* nextAligned = _values;
    uint8_t* nextByte = _values + alignedSize;
    for (uint16_t asap = 1; asap <= goCount; asap++)
    {
        GroupObject& go = _groupObjects[asap - 1];
        const size_t size = commonValueSize(go._dataLength, go.sizeInMemory());
        uint8_t*& next = size > 1 ? nextAligned : nextByte;
        go._data = next;
        next += size;

        if (go.valueReadOnInit())
            go.requestObjectRead();
    }

    return true;
}

void GroupObjectTableObject::freeGroupObjects()
{
    if (_groupObjects)
        delete[] _groupObjects;
    
    // after the group objects: they check whether their value belongs to this block
    delete[] _values;

    _values = 0;
    _valuesSize = 0;
    _groupObjectCount = 0;
    _groupObjects = 0;
}
