#pragma once
#include <stddef.h>
#include <stdint.h>

/**
 * Receives the state of an object piece by piece while it is saved.
 */
class SaveSink
{
  public:
    virtual void write(const uint8_t* data, size_t size) = 0;
};

/**
 * Interface for classes that can save and restore data from a buffer. 
 */
class SaveRestore
{
  public:
    /**
     * This method is called when the object should save its state to the buffer.
     *  
     * @param buffer The buffer the object should save its state to.
     * 
     * @return The buffer plus the size of the object state. The next object will use this value as 
     * the start of its buffer.
     */
    virtual uint8_t* save(uint8_t* buffer)
    {
        return buffer;
    }
    
    /**
     * This method is called when the object should restore its state from the buffer.
     *  
     * @param buffer The buffer the object should restore its state from.
     * 
     * @return The buffer plus the size of the object state. The next object will use this value as 
     * the start of its buffer.
     */
    virtual const uint8_t* restore(const uint8_t* buffer)
    {
        return buffer;
    }
    
    /**
     * @return The maximum number of bytes the object needs to save its state. 
     */
    virtual uint16_t saveSize()
    {
        return 0;
    }

    /**
     * Writes the same octets as save() to the sink. This default collects them in a buffer of saveSize() on the
     * stack. Objects with a large state have to override it and write their data in pieces.
     */
    virtual void saveTo(SaveSink& sink)
    {
        const uint16_t size = saveSize();
        uint8_t buffer[size > 0 ? size : 1];
        sink.write(buffer, save(buffer) - buffer);
    }
};