// Local experimental fixtures; GPL-2.0-or-later, like Vita3K.
#include <gtest/gtest.h>
#include <mem/state.h>
#include <ngs/state.h>
#include <ngs/system.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <new>

namespace {
thread_local int allocations_until_failure = -1;
}

// Failure injection lives only in the fixture executable. The linked NGS
// library is the same one used by the application, without test-only hooks.
void *operator new(std::size_t size) {
    if (allocations_until_failure == 0) {
        allocations_until_failure = -1;
        throw std::bad_alloc();
    }
    if (allocations_until_failure > 0)
        --allocations_until_failure;
    if (void *pointer = std::malloc(size ? size : 1))
        return pointer;
    throw std::bad_alloc();
}
void *operator new[](std::size_t size) { return ::operator new(size); }
void operator delete(void *pointer) noexcept { std::free(pointer); }
void operator delete[](void *pointer) noexcept { std::free(pointer); }
void operator delete(void *pointer, std::size_t) noexcept { std::free(pointer); }
void operator delete[](void *pointer, std::size_t) noexcept { std::free(pointer); }

namespace {
class RackStorageTest : public testing::Test {
protected:
    MemState mem;
    ngs::State state;
    ngs::System *system = nullptr;
    SceNgsRackDescription description{};
    std::vector<Address> caller_allocations;

    void SetUp() override {
        ASSERT_TRUE(init(mem, false));
        ASSERT_TRUE(ngs::init(state, mem));
        state.private_rack_storage = true;
        SceNgsSystemInitParams params{ 4, 128, 512, 48000, 0 };
        const Address address = caller_memory(sizeof(ngs::System));
        ASSERT_TRUE(ngs::init_system(state, mem, &params, Ptr<void>(address), sizeof(ngs::System)));
        system = Ptr<ngs::System>(address).get(mem);
        description.definition = ngs::get_voice_definition(state, mem, ngs::BussType::BUSS_SIMPLE_ATRAC9);
        description.voice_count = 32;
        description.channels_per_voice = 1;
        description.patches_per_output = 2;
    }

    void TearDown() override {
        if (!mem.memory)
            return;
        ngs::deinit(state, mem);
        EXPECT_EQ(ngs::rack_storage_stats(state).blocks, 0u);
        for (Address address : caller_allocations)
            deallocate(mem, address);
        deinit_mem(mem);
    }

    Address caller_memory(uint32_t size) {
        Address address = alloc(mem, size, "NGS fixture caller");
        EXPECT_NE(address, 0u);
        if (address)
            caller_allocations.push_back(address);
        return address;
    }

    uint32_t required_size() {
        return ngs::Rack::get_required_memspace_size(mem, &description);
    }

    size_t live_racks() {
        return std::count_if(system->racks.begin(), system->racks.end(), [](auto *rack) { return rack != nullptr; });
    }

    void release_system_and_storage() {
        auto *owner = system;
        ngs::release_system(state, mem, system);
        system = nullptr;
        ngs::reclaim_rack_storage(state, mem, owner);
    }
};

TEST_F(RackStorageTest, RelocatesObservedLayoutAndPreservesCallerBytes) {
    ASSERT_EQ(sizeof(ngs::Rack), 112u);
    ASSERT_EQ(sizeof(ngs::Voice), 248u);
    ASSERT_EQ(sizeof(ngs::Patch), 36u);
    ASSERT_EQ(sizeof(ngs::System), 280u);
    const uint32_t size = required_size();
    ASSERT_EQ(size, 33648u); // Frozen 32-Voice, SimpleAtrac9 reproducer.
    uint32_t checked = 0;
    ASSERT_TRUE(ngs::Rack::get_required_memspace_size_checked(mem, description, checked));
    ASSERT_EQ(checked, size);
    SceNgsBufferInfo info{ Ptr<void>(caller_memory(size)), size };
    auto *caller = info.data.cast<uint8_t>().get(mem);
    std::memset(caller, 0xA5, size);
    const uint32_t sentinel = 0x812627FC;
    std::memcpy(caller + 14796, &sentinel, sizeof(sentinel));
    const std::vector<uint8_t> before(caller, caller + size);
    const Address original_address = info.data.address();
    Ptr<ngs::Rack> handle;
    ASSERT_TRUE(ngs::init_rack_storage(state, mem, system, info, description, handle));
    ASSERT_NE(handle.address(), original_address);
    EXPECT_EQ(info.data.address(), original_address);
    EXPECT_EQ(info.size, size);
    EXPECT_EQ(std::memcmp(caller, before.data(), size), 0);
    auto *rack = handle.get(mem);
    ASSERT_EQ(rack->voices.size(), 32u);
    ASSERT_EQ(rack->modules.size(), 6u);
    const auto in_backing = [&](Address address, uint32_t bytes) {
        return address >= handle.address() && uint64_t(address) + bytes <= uint64_t(handle.address()) + size;
    };
    for (const auto voice_handle : rack->voices) {
        ASSERT_TRUE(in_backing(voice_handle.address(), sizeof(ngs::Voice)));
        for (auto &data : voice_handle.get(mem)->datas)
            EXPECT_TRUE(in_backing(data.info.data.address(), data.info.size * 2));
    }
    auto *voice = rack->voices[0].get(mem);
    auto &data = voice->datas[1]; // Equalizer; its change hook is inert.
    std::memset(data.info.data.get(mem), 0, data.info.size);
    auto *locked = data.lock_params(mem);
    ASSERT_NE(locked, nullptr);
    EXPECT_TRUE(in_backing(locked->data.address(), locked->size));
    locked->data.cast<uint8_t>().get(mem)[4] = 0x5A;
    ASSERT_TRUE(data.unlock_params(mem));
    EXPECT_EQ(data.get_parameters<uint8_t>(mem)[4], 0x5A);
    const auto patch = voice->patch(mem, 0, 0, 0, rack->voices[0], rack->voices[1]);
    ASSERT_TRUE(patch);
    EXPECT_TRUE(in_backing(patch.address(), sizeof(ngs::Patch)));
    EXPECT_EQ(std::memcmp(caller, before.data(), size), 0);
    EXPECT_EQ(ngs::rack_storage_stats(state).active_bytes, size);
}

TEST_F(RackStorageTest, BaselinePolicyReproducesSentinelOverwrite) {
    state.private_rack_storage = false;
    const uint32_t size = required_size();
    SceNgsBufferInfo info{ Ptr<void>(caller_memory(size)), size };
    auto *caller = info.data.cast<uint8_t>().get(mem);
    const uint32_t sentinel = 0x812627FC;
    std::memcpy(caller + 14796, &sentinel, sizeof(sentinel));
    Ptr<ngs::Rack> handle;
    ASSERT_TRUE(ngs::init_rack_storage(state, mem, system, info, description, handle));
    EXPECT_EQ(handle.address(), info.data.address());
    uint32_t after;
    std::memcpy(&after, caller + 14796, sizeof(after));
    EXPECT_EQ(after, 0u);
    EXPECT_EQ(ngs::rack_storage_stats(state).blocks, 0u);
}

TEST_F(RackStorageTest, AllDefinitionsAtQueriedCapacity) {
    // 18 definitions x 2 channels x 2 patch counts x 2 capacities x
    // 2 storage policies. One Voice keeps this a game-free boundary fixture.
    state.rack_probe_enabled = false;
    for (uint32_t type = 0; type < uint32_t(ngs::BussType::BUSS_MAX); ++type) {
        for (int channels : { 1, 2 }) {
            for (int patches : { 0, 1 }) {
                for (uint32_t extra : { 0u, 4u }) {
                    for (bool private_storage : { false, true }) {
                        SCOPED_TRACE(testing::Message() << "type=" << type << " channels=" << channels
                                                        << " patches=" << patches << " extra=" << extra << " private=" << private_storage);
                        description.definition = ngs::get_voice_definition(state, mem, static_cast<ngs::BussType>(type));
                        description.voice_count = 1;
                        description.channels_per_voice = channels;
                        description.max_patches_per_input = 66;
                        description.patches_per_output = patches;
                        const auto size = required_size();
                        uint32_t checked = 0;
                        ASSERT_TRUE(ngs::Rack::get_required_memspace_size_checked(mem, description, checked));
                        ASSERT_EQ(size, checked);
                        SceNgsBufferInfo info{ Ptr<void>(caller_memory(size + extra)), size + extra };
                        auto *caller = info.data.cast<uint8_t>().get(mem);
                        std::memset(caller, 0xA5, info.size);
                        const std::vector<uint8_t> before(caller, caller + info.size);
                        state.private_rack_storage = private_storage;
                        const auto blocks = ngs::rack_storage_stats(state).blocks;
                        Ptr<ngs::Rack> handle;
                        const bool success = ngs::init_rack_storage(state, mem, system, info, description, handle);
                        std::printf("NGS_MATRIX type=%u channels=%d patches=%d extra=%u private=%d required=%u success=%d\n",
                            type, channels, patches, extra, private_storage, size, success);
                        EXPECT_TRUE(success);
                        if (private_storage)
                            EXPECT_EQ(std::memcmp(caller, before.data(), info.size), 0);
                        if (success) {
                            EXPECT_EQ(handle.get(mem)->voices.size(), 1u);
                            EXPECT_EQ(handle.get(mem)->vdef->type, static_cast<ngs::BussType>(type));
                            ngs::release_rack(state, mem, system, handle.get(mem));
                        } else {
                            EXPECT_FALSE(handle);
                            EXPECT_EQ(ngs::rack_storage_stats(state).blocks, blocks);
                        }
                        EXPECT_EQ(live_racks(), 0u);
                    }
                }
            }
        }
    }
}

TEST_F(RackStorageTest, ReadOnlyProbeBoundsAndEightSampleLimit) {
    state.rack_probe_enabled = true;
    state.rack_probe_offset = 14796;
    const auto size = required_size();
    SceNgsBufferInfo info{ Ptr<void>(caller_memory(size)), size };
    auto *caller = info.data.cast<uint8_t>().get(mem);
    std::memset(caller, 0xA5, size);
    const std::vector<uint8_t> before(caller, caller + size);
    for (uint32_t sample = 1; sample <= 10; ++sample) {
        // Last two reads must be skipped by the eight-sample cap.
        if (sample >= 9)
            state.rack_probe_offset = std::numeric_limits<uint32_t>::max();
        Ptr<ngs::Rack> handle;
        ASSERT_TRUE(ngs::init_rack_storage(state, mem, system, info, description, handle));
        EXPECT_EQ(state.rack_probe_samples, std::min(sample, 8u));
        EXPECT_EQ(std::memcmp(caller, before.data(), size), 0);
        ngs::release_rack(state, mem, system, handle.get(mem));
    }
    // An opted-in, overflowing offset also safely skips a read before the cap.
    state.rack_probe_samples = 0;
    Ptr<ngs::Rack> handle;
    ASSERT_TRUE(ngs::init_rack_storage(state, mem, system, info, description, handle));
    EXPECT_EQ(state.rack_probe_samples, 1u);
    EXPECT_EQ(std::memcmp(caller, before.data(), size), 0);
}

TEST_F(RackStorageTest, EmptyParameterMasterInitializesOutputAndZeroVoiceRack) {
    description.definition = ngs::get_voice_definition(state, mem, ngs::BussType::BUSS_MASTER);
    description.voice_count = 1;
    description.channels_per_voice = 2;
    description.max_patches_per_input = 67;
    description.patches_per_output = 0;
    const auto size = required_size();
    ASSERT_EQ(size, sizeof(ngs::Rack) + sizeof(ngs::Voice));
    SceNgsBufferInfo info{ Ptr<void>(caller_memory(size)), size };
    std::memset(info.data.get(mem), 0xA5, size);
    Ptr<ngs::Rack> handle;
    ASSERT_TRUE(ngs::init_rack_storage(state, mem, system, info, description, handle));
    auto *rack = handle.get(mem);
    ASSERT_EQ(rack->modules.size(), 2u);
    auto *voice = rack->voices[0].get(mem);
    for (auto &data : voice->datas)
        EXPECT_EQ(data.info.size, 0u);
    // Output module must initialize its real host PCM state despite having
    // no guest parameter storage. This does not open an audio device.
    EXPECT_EQ(voice->datas[1].guest_state_data.size(), system->granularity * sizeof(uint16_t) * 2);
    EXPECT_TRUE(std::all_of(info.data.cast<uint8_t>().get(mem), info.data.cast<uint8_t>().get(mem) + size,
        [](uint8_t byte) { return byte == 0xA5; }));
    ngs::release_rack(state, mem, system, rack);
    description.voice_count = 0;
    info = { Ptr<void>(caller_memory(required_size())), required_size() };
    ASSERT_EQ(info.size, sizeof(ngs::Rack));
    ASSERT_TRUE(ngs::init_rack_storage(state, mem, system, info, description, handle));
    EXPECT_TRUE(handle.get(mem)->voices.empty());
}

TEST_F(RackStorageTest, TraceIncludesRejectionAndLimitsAllAttemptsToEight) {
    state.rack_trace_enabled = true;
    const auto size = required_size();
    SceNgsBufferInfo info{ Ptr<void>(caller_memory(size)), size - 1 };
    Ptr<ngs::Rack> handle(0x12345678);
    EXPECT_FALSE(ngs::init_rack_storage(state, mem, system, info, description, handle));
    EXPECT_EQ(state.rack_trace_samples, 1u);
    EXPECT_EQ(handle.address(), 0x12345678u);
    EXPECT_EQ(ngs::rack_storage_stats(state).blocks, 0u);
    info.size = size;
    for (uint32_t attempt = 2; attempt <= 10; ++attempt) {
        ASSERT_TRUE(ngs::init_rack_storage(state, mem, system, info, description, handle));
        EXPECT_EQ(state.rack_trace_samples, std::min(attempt, 8u));
        ngs::release_rack(state, mem, system, handle.get(mem));
    }
}

TEST_F(RackStorageTest, ReleaseReturnsCallbackHandleAndRetainsBackingUntilSystemEnd) {
    const auto size = required_size();
    SceNgsBufferInfo info{ Ptr<void>(caller_memory(size)), size };
    Ptr<ngs::Rack> handle;
    ASSERT_TRUE(ngs::init_rack_storage(state, mem, system, info, description, handle));
    Address callback_argument;
    {
        const std::lock_guard lock(system->voice_scheduler.mutex);
        callback_argument = ngs::release_rack(state, mem, system, handle.get(mem));
    }
    // Tests the production helper consumed by the async scheduler. Does not
    // execute a guest callback or claim live scheduler-thread coverage.
    EXPECT_EQ(callback_argument, handle.address());
    EXPECT_EQ(live_racks(), 0u);
    auto stats = ngs::rack_storage_stats(state);
    EXPECT_EQ(stats.active_bytes, 0u);
    EXPECT_EQ(stats.retired_bytes, size);
    EXPECT_TRUE(is_valid_addr(mem, handle.address()));
    release_system_and_storage();
    EXPECT_FALSE(is_valid_addr(mem, handle.address()));
    EXPECT_EQ(ngs::rack_storage_stats(state).blocks, 0u);
    ngs::reclaim_rack_storage(state, mem); // No double free.
}

TEST_F(RackStorageTest, SystemEndReclaimsBothActiveAndRetiredRacks) {
    const auto size = required_size();
    SceNgsBufferInfo info{ Ptr<void>(caller_memory(size)), size };
    Ptr<ngs::Rack> retired, active;
    ASSERT_TRUE(ngs::init_rack_storage(state, mem, system, info, description, retired));
    {
        const std::lock_guard lock(system->voice_scheduler.mutex);
        ngs::release_rack(state, mem, system, retired.get(mem));
    }
    ASSERT_TRUE(ngs::init_rack_storage(state, mem, system, info, description, active));
    EXPECT_NE(active.address(), retired.address());
    EXPECT_EQ(ngs::rack_storage_stats(state).blocks, 2u);
    release_system_and_storage();
    EXPECT_FALSE(is_valid_addr(mem, retired.address()));
    EXPECT_FALSE(is_valid_addr(mem, active.address()));
    EXPECT_EQ(ngs::rack_storage_stats(state).blocks, 0u);
}

TEST_F(RackStorageTest, InvalidCapacityAndOverflowDoNotPublishOrAllocate) {
    const auto size = required_size();
    SceNgsBufferInfo info{ Ptr<void>(caller_memory(size)), size - 1 };
    const auto free_before = mem_available(mem);
    Ptr<ngs::Rack> handle(0x12345678);
    EXPECT_FALSE(ngs::init_rack_storage(state, mem, system, info, description, handle));
    EXPECT_EQ(handle.address(), 0x12345678u);
    info.size = std::numeric_limits<uint32_t>::max();
    EXPECT_FALSE(ngs::init_rack_storage(state, mem, system, info, description, handle));
    auto invalid = description;
    invalid.voice_count = std::numeric_limits<int32_t>::max();
    invalid.patches_per_output = std::numeric_limits<int32_t>::max();
    uint32_t checked = 0;
    EXPECT_FALSE(ngs::Rack::get_required_memspace_size_checked(mem, invalid, checked));
    invalid = description;
    invalid.voice_count = -1;
    EXPECT_FALSE(ngs::Rack::get_required_memspace_size_checked(mem, invalid, checked));
    EXPECT_EQ(mem_available(mem), free_before);
    EXPECT_EQ(ngs::rack_storage_stats(state).blocks, 0u);
    EXPECT_EQ(live_racks(), 0u);
}

TEST_F(RackStorageTest, PartialModuleConstructionRollsBackBeforePublication) {
    // Room for Rack, one Voice and Atrac9's two parameter buffers, then
    // deliberately insufficient room for the next module's buffers.
    const uint32_t tiny = sizeof(ngs::Rack) + sizeof(ngs::Voice) + 96 * 2 + 4;
    SceNgsBufferInfo info{ Ptr<void>(caller_memory(tiny)), tiny };
    const auto free_before = mem_available(mem);
    const char *stage = nullptr;
    EXPECT_FALSE(ngs::init_rack(state, mem, system, &info, &description, &stage));
    EXPECT_STREQ(stage, "parameter_allocation");
    EXPECT_EQ(live_racks(), 0u);
    EXPECT_EQ(mem_available(mem), free_before);
    EXPECT_EQ(ngs::rack_storage_stats(state).blocks, 0u);
}

TEST_F(RackStorageTest, GuestAllocationFailureLeavesNoPendingOwner) {
    const auto size = required_size();
    SceNgsBufferInfo info{ Ptr<void>(caller_memory(size)), 1024 * 1024 };
    // Reserve address-space bits, not physical pages, to force the real
    // allocator to fail without committing/zeroing gigabytes of RAM.
    constexpr uint32_t first = 0x80040000 / KiB(4);
    constexpr uint32_t count = (0xFFFF0000ULL - 0x80040000) / KiB(4);
    ASSERT_GE(mem.allocator.allocate_at(first, count), 0);
    struct Reservation {
        MemState &mem;
        ~Reservation() { mem.allocator.free(first, count); }
    } reservation{ mem };
    Ptr<ngs::Rack> handle(0x12345678);
    EXPECT_FALSE(ngs::init_rack_storage(state, mem, system, info, description, handle));
    EXPECT_EQ(handle.address(), 0x12345678u);
    EXPECT_EQ(ngs::rack_storage_stats(state).blocks, 0u);
    EXPECT_EQ(live_racks(), 0u);
}

TEST_F(RackStorageTest, HostConstructionFailuresReturnOwnedBacking) {
    const auto size = required_size();
    SceNgsBufferInfo info{ Ptr<void>(caller_memory(size)), size };
    auto *caller = info.data.cast<uint8_t>().get(mem);
    std::memset(caller, 0xA5, size);
    const auto free_before = mem_available(mem);
    // Covers registry insertion, pool metadata, module factories and partial
    // Voice construction. Fail once, so rollback/logging can allocate normally.
    for (int point = 0; point < 40; ++point) {
        Ptr<ngs::Rack> handle(0x12345678);
        allocations_until_failure = point;
        bool success = ngs::init_rack_storage(state, mem, system, info, description, handle);
        allocations_until_failure = -1;
        ASSERT_FALSE(success) << "failure point " << point;
        EXPECT_EQ(handle.address(), 0x12345678u);
        EXPECT_EQ(mem_available(mem), free_before);
        EXPECT_EQ(live_racks(), 0u);
        EXPECT_EQ(ngs::rack_storage_stats(state).blocks, 0u);
        EXPECT_TRUE(std::all_of(caller, caller + size, [](uint8_t value) { return value == 0xA5; }));
    }
}

TEST_F(RackStorageTest, NgsDeinitDrainsLiveOwnershipBeforeMemoryTeardown) {
    const auto size = required_size();
    SceNgsBufferInfo info{ Ptr<void>(caller_memory(size)), size };
    Ptr<ngs::Rack> handle;
    ASSERT_TRUE(ngs::init_rack_storage(state, mem, system, info, description, handle));
    ngs::deinit(state, mem);
    system = nullptr;
    EXPECT_TRUE(state.systems.empty());
    EXPECT_EQ(ngs::rack_storage_stats(state).blocks, 0u);
    EXPECT_FALSE(is_valid_addr(mem, handle.address()));
}
} // namespace
