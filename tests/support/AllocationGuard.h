#pragma once

/** Counts the memory allocations made by the current thread while it exists.

    The audio thread must never ask the system for memory: the answer can
    take long enough for the sound to drop out. The test executable replaces
    the global allocation functions (see AllocationGuard.cpp) so that a test
    can prove a stretch of code asks for none. */
class AllocationGuard
{
public:
    AllocationGuard() noexcept;
    ~AllocationGuard() noexcept;

    /** Allocations made by this thread since the guard was created. */
    long getCount() const noexcept;

    AllocationGuard (const AllocationGuard&) = delete;
    AllocationGuard& operator= (const AllocationGuard&) = delete;

private:
    long countAtStart = 0;
};
