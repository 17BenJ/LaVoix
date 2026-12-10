#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

namespace scan
{
/** Hands an object that never changes from the threads that make it to the
    audio thread that reads it. The audio thread never waits, never
    allocates and never frees.

    A maker publishes a new object; the reader picks it up at its next
    read() and gives back the one it held, which the next maker to come by
    lets go of. */
template <typename Object>
class Handover
{
public:
    /** Starts from an empty Object. */
    Handover() : current (std::make_shared<const Object>())
    {
        for (auto& slot : givenBack)
            slot.store (nullptr, std::memory_order_relaxed);

        alive.push_back (current);
        inHand = current.get();
    }

    /** The last one published. Not for the audio thread. */
    std::shared_ptr<const Object> latest() const
    {
        const std::lock_guard<std::mutex> guard (lock);
        return current;
    }

    /** `makeNext (const Object& latest)` returns the next one as a
        std::shared_ptr<const Object>, or null to change nothing. It is
        called with every other change shut out. Not for the audio thread. */
    template <typename Change>
    void change (Change&& makeNext)
    {
        const std::lock_guard<std::mutex> guard (lock);
        collect();

        const Object& latestOne = *current;
        std::shared_ptr<const Object> next = makeNext (latestOne);

        if (next == nullptr)
            return;

        alive.push_back (next);

        // One that was offered and never taken is nobody's any more.
        if (const Object* untaken = offered.exchange (next.get(), std::memory_order_acq_rel))
            letGo (untaken);

        current = std::move (next);
    }

    /** For a next one that takes a while to make. `makeNext (const Object&
        latest)` returns it, or null to change nothing; `wanted()` says, with
        every other change shut out, whether it is still to be published.

        The next one is first made away from the lock, and published if
        nobody changed anything meanwhile; if somebody did, it is made again
        from what they left. After `patience` tries overtaken that way it is
        made with every other change shut out: whoever changes the object
        without rest cannot keep it waiting for ever.

        Returns whether something was published. Not for the audio thread. */
    template <typename Make, typename Wanted>
    bool changeAtLength (Make&& makeNext, Wanted&& wanted, int patience = 3)
    {
        for (int tries = 0; tries < patience; ++tries)
        {
            const auto base = latest();
            std::shared_ptr<const Object> next = makeNext (*base);

            if (next == nullptr)
                return false;

            bool published = false, overtaken = false;

            change ([&] (const Object& latestOne) -> std::shared_ptr<const Object>
            {
                if (! wanted())
                    return nullptr;

                // `base` is still held, so nothing else can have its address.
                if (&latestOne != base.get())
                {
                    overtaken = true;
                    return nullptr;
                }

                published = true;
                return next;
            });

            if (! overtaken)
                return published;
        }

        bool published = false;

        change ([&] (const Object& latestOne) -> std::shared_ptr<const Object>
        {
            if (! wanted())
                return nullptr;

            std::shared_ptr<const Object> next = makeNext (latestOne);
            published = next != nullptr;
            return next;
        });

        return published;
    }

    /** The audio thread's: the last one published, as far as it knows. */
    const Object& read() noexcept
    {
        // A new one is taken only if the one in hand can be given back.
        if (offered.load (std::memory_order_acquire) != nullptr)
        {
            if (auto* slot = freeSlot())
            {
                if (const Object* fresh = offered.exchange (nullptr, std::memory_order_acq_rel))
                {
                    slot->store (inHand, std::memory_order_release);
                    inHand = fresh;
                    ++takes;
                }
            }
        }

        return *inHand;
    }

    /** The audio thread's: how many times read() has come back with another object. */
    std::uint32_t getTakeCount() const noexcept { return takes; }

private:
    using Slot = std::atomic<const Object*>;

    // Only the reader fills a slot, so one it finds empty stays empty.
    Slot* freeSlot() noexcept
    {
        for (auto& slot : givenBack)
            if (slot.load (std::memory_order_acquire) == nullptr)
                return &slot;

        return nullptr;
    }

    void collect()
    {
        for (auto& slot : givenBack)
            if (const Object* back = slot.exchange (nullptr, std::memory_order_acq_rel))
                letGo (back);
    }

    void letGo (const Object* object)
    {
        alive.erase (std::remove_if (alive.begin(), alive.end(),
                                     [object] (const std::shared_ptr<const Object>& one) { return one.get() == object; }),
                     alive.end());
    }

    mutable std::mutex lock;
    std::shared_ptr<const Object> current;            // under the lock
    std::vector<std::shared_ptr<const Object>> alive; // under the lock: all that the reader may still hold or be given

    std::atomic<const Object*> offered { nullptr };
    std::array<Slot, 4> givenBack;

    // The reader's
    const Object* inHand = nullptr;
    std::uint32_t takes = 0;
};
} // namespace scan
