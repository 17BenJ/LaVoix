#include "AllocationGuard.h"

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <new>

#if defined (_WIN32)
 #include <malloc.h>
#endif

namespace
{
thread_local int guardsAlive = 0;
thread_local long allocations = 0;

// One allocator for every request, whatever its alignment, so that any
// operator delete can free what any operator new returned.
void* allocate (std::size_t size, std::size_t alignment) noexcept
{
    if (guardsAlive > 0)
        ++allocations;

    size = std::max (size, (std::size_t) 1);
    alignment = std::max (alignment, alignof (std::max_align_t));

#if defined (_WIN32)
    return _aligned_malloc (size, alignment);
#else
    void* memory = nullptr;
    return posix_memalign (&memory, alignment, size) == 0 ? memory : nullptr;
#endif
}

void release (void* memory) noexcept
{
#if defined (_WIN32)
    _aligned_free (memory);
#else
    std::free (memory);
#endif
}

void* allocateOrThrow (std::size_t size, std::size_t alignment)
{
    if (void* memory = allocate (size, alignment))
        return memory;

    throw std::bad_alloc();
}
} // namespace

AllocationGuard::AllocationGuard() noexcept : countAtStart (allocations)
{
    ++guardsAlive;
}

AllocationGuard::~AllocationGuard() noexcept
{
    --guardsAlive;
}

long AllocationGuard::getCount() const noexcept
{
    return allocations - countAtStart;
}

//==============================================================================
// Every form of operator new and delete, so that nothing slips past.
void* operator new (std::size_t size) { return allocateOrThrow (size, 1); }
void* operator new[] (std::size_t size) { return allocateOrThrow (size, 1); }
void* operator new (std::size_t size, const std::nothrow_t&) noexcept { return allocate (size, 1); }
void* operator new[] (std::size_t size, const std::nothrow_t&) noexcept { return allocate (size, 1); }

void* operator new (std::size_t size, std::align_val_t alignment) { return allocateOrThrow (size, (std::size_t) alignment); }
void* operator new[] (std::size_t size, std::align_val_t alignment) { return allocateOrThrow (size, (std::size_t) alignment); }
void* operator new (std::size_t size, std::align_val_t alignment, const std::nothrow_t&) noexcept { return allocate (size, (std::size_t) alignment); }
void* operator new[] (std::size_t size, std::align_val_t alignment, const std::nothrow_t&) noexcept { return allocate (size, (std::size_t) alignment); }

void operator delete (void* memory) noexcept { release (memory); }
void operator delete[] (void* memory) noexcept { release (memory); }
void operator delete (void* memory, std::size_t) noexcept { release (memory); }
void operator delete[] (void* memory, std::size_t) noexcept { release (memory); }
void operator delete (void* memory, const std::nothrow_t&) noexcept { release (memory); }
void operator delete[] (void* memory, const std::nothrow_t&) noexcept { release (memory); }

void operator delete (void* memory, std::align_val_t) noexcept { release (memory); }
void operator delete[] (void* memory, std::align_val_t) noexcept { release (memory); }
void operator delete (void* memory, std::size_t, std::align_val_t) noexcept { release (memory); }
void operator delete[] (void* memory, std::size_t, std::align_val_t) noexcept { release (memory); }
void operator delete (void* memory, std::align_val_t, const std::nothrow_t&) noexcept { release (memory); }
void operator delete[] (void* memory, std::align_val_t, const std::nothrow_t&) noexcept { release (memory); }
