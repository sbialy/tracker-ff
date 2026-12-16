// Loader core of the Polyend Tracker Community Edition .psyn host, copied function for function from
// tracker-ce origin/main 95333a0870c2722c15795f7596425e8e882ec3e1 synth/source/synths/PsynLoader.cpp
// (lines 30-185 ArenaAllocator, 365-407 patchThumbMovwMovt and syncInstructionCache, 1106-1117 fnv1aUpdate).
// The bodies between the BEGIN VERBATIM and END VERBATIM marks are byte for byte the upstream text, so a later upstream change is a
// plain copy again. Only the include list and the namespace around them are ours.
//
// Copyright (c) 2020-2026 Polyend Sp. z o.o. and Polyend Tracker Community Edition Contributors
// Licensed under the Polyend Tracker Community Edition License (MIT License with Wholesale Commercial Clone Restriction),
// full text in licenses/LICENSE-tracker-ce-psyn-host.txt. The MIT permission notice there applies to this file.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace polysynth
{
namespace psynup
{
// BEGIN VERBATIM PsynLoader.cpp:30-185
class ArenaAllocator
{
  public:
    struct alignas(32) BlockHeader
    {
        size_t size; // Usable payload size (always a multiple of 32)
        BlockHeader* next;
        BlockHeader* prev;
        uint32_t used;
        uint32_t magic;
        int32_t ownerPluginIdx;
        uint32_t pad;
    };
    static_assert(sizeof(BlockHeader) == 32, "BlockHeader must be 32 bytes");

    static constexpr uint32_t kBlockMagic = 0x5053424Cu; // "PSBL"

    void init(void* base, size_t totalBytes)
    {
        if (base == nullptr || totalBytes <= sizeof(BlockHeader) * 2)
        {
            head_ = nullptr;
            totalBytes_ = 0;
            usedBytes_ = 0;
            return;
        }
        uintptr_t rawAddr = reinterpret_cast<uintptr_t>(base);
        uintptr_t alignedAddr = (rawAddr + 31u) & ~static_cast<uintptr_t>(31u);
        size_t usableTotal = (totalBytes - (alignedAddr - rawAddr)) & ~static_cast<size_t>(31u);

        head_ = reinterpret_cast<BlockHeader*>(alignedAddr);
        head_->size = usableTotal - sizeof(BlockHeader);
        head_->next = nullptr;
        head_->prev = nullptr;
        head_->used = 0;
        head_->magic = kBlockMagic;
        head_->ownerPluginIdx = -1;
        head_->pad = 0;

        totalBytes_ = usableTotal;
        usedBytes_ = 0;
    }

    bool isInitialized() const { return head_ != nullptr; }
    size_t usedBytes() const { return usedBytes_; }
    size_t totalBytes() const { return totalBytes_; }

    void* alloc(size_t size, size_t alignment = 32, int32_t ownerPluginIdx = -1)
    {
        if (head_ == nullptr || size == 0)
        {
            return nullptr;
        }
        (void)alignment; // All blocks and payloads are 32-byte aligned
        size_t alignedSize = (size + 31u) & ~static_cast<size_t>(31u);

        for (BlockHeader* cur = head_; cur != nullptr; cur = cur->next)
        {
            if (!cur->used && cur->size >= alignedSize)
            {
                if (cur->size >= alignedSize + sizeof(BlockHeader) + 32u)
                {
                    auto* split = reinterpret_cast<BlockHeader*>(
                      reinterpret_cast<uint8_t*>(cur) + sizeof(BlockHeader) + alignedSize);
                    split->size = cur->size - alignedSize - sizeof(BlockHeader);
                    split->next = cur->next;
                    split->prev = cur;
                    split->used = 0;
                    split->magic = kBlockMagic;
                    split->ownerPluginIdx = -1;
                    split->pad = 0;
                    if (cur->next != nullptr)
                    {
                        cur->next->prev = split;
                    }
                    cur->next = split;
                    cur->size = alignedSize;
                }
                cur->used = 1;
                cur->ownerPluginIdx = ownerPluginIdx;
                usedBytes_ += cur->size + sizeof(BlockHeader);
                void* payload = reinterpret_cast<uint8_t*>(cur) + sizeof(BlockHeader);
                std::memset(payload, 0, cur->size);
                return payload;
            }
        }
        return nullptr;
    }

    void free(void* ptr)
    {
        if (ptr == nullptr || head_ == nullptr)
        {
            return;
        }
        auto* blk = reinterpret_cast<BlockHeader*>(static_cast<uint8_t*>(ptr) - sizeof(BlockHeader));
        if (blk->magic != kBlockMagic || !blk->used)
        {
            return;
        }
        blk->used = 0;
        blk->ownerPluginIdx = -1;
        if (usedBytes_ >= blk->size + sizeof(BlockHeader))
        {
            usedBytes_ -= blk->size + sizeof(BlockHeader);
        }

        // Coalesce with next block if free
        if (blk->next != nullptr && !blk->next->used)
        {
            BlockHeader* nextBlk = blk->next;
            blk->size += sizeof(BlockHeader) + nextBlk->size;
            blk->next = nextBlk->next;
            if (blk->next != nullptr)
            {
                blk->next->prev = blk;
            }
        }
        // Coalesce with prev block if free
        if (blk->prev != nullptr && !blk->prev->used)
        {
            BlockHeader* prevBlk = blk->prev;
            prevBlk->size += sizeof(BlockHeader) + blk->size;
            prevBlk->next = blk->next;
            if (prevBlk->next != nullptr)
            {
                prevBlk->next->prev = prevBlk;
            }
        }
    }

    void freeAllOwnedBy(int32_t ownerPluginIdx)
    {
        if (head_ == nullptr || ownerPluginIdx < 0)
        {
            return;
        }
        for (BlockHeader* cur = head_; cur != nullptr;)
        {
            BlockHeader* next = cur->next;
            if (cur->used && cur->ownerPluginIdx == ownerPluginIdx)
            {
                free(reinterpret_cast<uint8_t*>(cur) + sizeof(BlockHeader));
                // Coalescing may merge `cur` with `prev` or `next`; restart cleanly from head_.
                cur = head_;
                continue;
            }
            cur = next;
        }
    }

  private:
    BlockHeader* head_ = nullptr;
    size_t totalBytes_ = 0;
    size_t usedBytes_ = 0;
};
// END VERBATIM

// BEGIN VERBATIM PsynLoader.cpp:365-407
void patchThumbMovwMovt(uint8_t* loc, uint16_t imm16)
{
    uint16_t hw1 = 0;
    uint16_t hw2 = 0;
    std::memcpy(&hw1, loc, 2);
    std::memcpy(&hw2, loc + 2, 2);

    uint16_t imm4 = (imm16 >> 12) & 0xFu;
    uint16_t iBit = (imm16 >> 11) & 0x1u;
    uint16_t imm3 = (imm16 >> 8) & 0x7u;
    uint16_t imm8 = imm16 & 0xFFu;

    hw1 = static_cast<uint16_t>((hw1 & ~(0x040Fu)) | (iBit << 10) | imm4);
    hw2 = static_cast<uint16_t>((hw2 & ~(0x70FFu)) | (imm3 << 12) | imm8);

    std::memcpy(loc, &hw1, 2);
    std::memcpy(loc + 2, &hw2, 2);
}

void syncInstructionCache([[maybe_unused]] void* addr, [[maybe_unused]] size_t size)
{
#if defined(__arm__) || defined(__thumb__)
    asm volatile("dsb 0xf" ::: "memory");
    asm volatile("isb 0xf" ::: "memory");

    // Cortex-M7 SCB->DCCIMVAC (0xE000EF70) and SCB->ICIALLU (0xE000EF50)
    volatile uint32_t* const scb_dccimvac = reinterpret_cast<volatile uint32_t*>(0xE000EF70u);
    volatile uint32_t* const scb_iciallu = reinterpret_cast<volatile uint32_t*>(0xE000EF50u);

    uintptr_t p = reinterpret_cast<uintptr_t>(addr) & ~static_cast<uintptr_t>(0x1Fu);
    uintptr_t end = reinterpret_cast<uintptr_t>(addr) + size;
    while (p < end)
    {
        *scb_dccimvac = static_cast<uint32_t>(p);
        p += 32u;
    }

    asm volatile("dsb 0xf" ::: "memory");
    *scb_iciallu = 0u;
    asm volatile("dsb 0xf" ::: "memory");
    asm volatile("isb 0xf" ::: "memory");
#endif
}
// END VERBATIM

// BEGIN VERBATIM PsynLoader.cpp:1106-1117
constexpr uint32_t kFnv1aOffsetBasis = 2166136261u;
constexpr uint32_t kFnv1aPrime = 16777619u;

uint32_t fnv1aUpdate(uint32_t hash, const uint8_t* data, size_t len)
{
    for (size_t i = 0; i < len; ++i)
    {
        hash ^= data[i];
        hash *= kFnv1aPrime;
    }
    return hash;
}
// END VERBATIM
}   // namespace psynup
}   // namespace polysynth
