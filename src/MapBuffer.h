#pragma once
#include <cstddef>
#include <cstring>

namespace MapBuffer
{
    // The native PNG placement renderer writes width*height bytes into a separate
    // buffer. Its caller must allocate it, including on a generated -> PNG switch.
    // Always replace it on receipt: a previous PNG may have smaller dimensions.
    template <class Allocate, class Release>
    bool prepare(
        void*& destination, const void* source, size_t bytes, Allocate allocate, Release release)
    {
        if (!source || !bytes || bytes > 64 * 1024 * 1024)
            return false;
        void* next = allocate(bytes);
        if (!next)
            return false;
        std::memcpy(next, source, bytes);
        release(destination);
        destination = next;
        return true;
    }
}
