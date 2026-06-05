

// D3D12 Memory Allocator - Optimized for AMD FX-8350 8-Core
// C++17, Visual Studio, Shader Model 6.6

#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include <memory>
#include <vector>
#include <mutex>
#include <shared_mutex>
#include <atomic>
#include <cstdint>

using Microsoft::WRL::ComPtr;

namespace D3D12MA {

// Forward declarations
class Allocator;
class Allocation;
class Pool;

// Allocation types
enum class AllocationType {
    COMMITTED,
    PLACED
};

// Memory pool types based on D3D12 heap types
enum class MemoryPoolType {
    DEFAULT,        // GPU only memory
    UPLOAD,         // CPU to GPU
    READBACK,       // GPU to CPU
    CUSTOM          // Custom heap properties
};

// Allocation flags
enum AllocationFlags : uint32_t {
    ALLOCATION_FLAG_NONE = 0,
    ALLOCATION_FLAG_COMMITTED = 1 << 0,
    ALLOCATION_FLAG_NEVER_ALLOCATE = 1 << 1,
    ALLOCATION_FLAG_WITHIN_BUDGET = 1 << 2,
    ALLOCATION_FLAG_UPPER_ADDRESS = 1 << 3
};

// Allocator creation flags
enum AllocatorFlags : uint32_t {
    ALLOCATOR_FLAG_NONE = 0,
    ALLOCATOR_FLAG_SINGLETHREADED = 1 << 0,
    ALLOCATOR_FLAG_ALWAYS_COMMITTED = 1 << 1,
    ALLOCATOR_FLAG_DEFAULT_POOLS_NOT_ZEROED = 1 << 2
};

// Allocation info structure
struct AllocationInfo {
    uint64_t offset;
    uint64_t size;
    void* mappedData;
    ID3D12Heap* heap;
    AllocationType type;
};

// Allocator statistics
struct Statistics {
    uint32_t blockCount;
    uint32_t allocationCount;
    uint64_t blockBytes;
    uint64_t allocationBytes;
};

struct DetailedStatistics {
    Statistics stats;
    uint32_t unusedRangeCount;
    uint64_t allocationSizeMin;
    uint64_t allocationSizeMax;
    uint64_t unusedRangeSizeMin;
    uint64_t unusedRangeSizeMax;
};

// Memory block for managing heap allocations
class MemoryBlock {
public:
    MemoryBlock(ComPtr<ID3D12Heap> heap, uint64_t size, uint64_t id);
    ~MemoryBlock();

    bool Allocate(uint64_t size, uint64_t alignment, uint64_t& outOffset);
    void Free(uint64_t offset, uint64_t size);
    
    ID3D12Heap* GetHeap() const { return m_heap.Get(); }
    uint64_t GetSize() const { return m_size; }
    uint64_t GetFreeSize() const { return m_freeSize; }
    bool IsEmpty() const { return m_freeSize == m_size; }

private:
    struct FreeBlock {
        uint64_t offset;
        uint64_t size;
    };

    ComPtr<ID3D12Heap> m_heap;
    uint64_t m_size;
    uint64_t m_freeSize;
    uint64_t m_id;
    std::vector<FreeBlock> m_freeBlocks;
    mutable std::mutex m_mutex;

    void CoalesceFreeBlocks();
};

// Allocation class representing a single allocation
class Allocation {
public:
    Allocation(MemoryBlock* block, uint64_t offset, uint64_t size, AllocationType type);
    ~Allocation();

    void GetInfo(AllocationInfo& outInfo) const;
    ID3D12Heap* GetHeap() const;
    uint64_t GetOffset() const { return m_offset; }
    uint64_t GetSize() const { return m_size; }
    
    HRESULT Map(uint32_t subresource, const D3D12_RANGE* readRange, void** ppData);
    void Unmap(uint32_t subresource, const D3D12_RANGE* writtenRange);

private:
    MemoryBlock* m_block;
    uint64_t m_offset;
    uint64_t m_size;
    AllocationType m_type;
    void* m_mappedData;
    std::atomic<uint32_t> m_mapCount;
};

// Memory pool for specific heap types
class Pool {
public:
    Pool(Allocator* allocator, const D3D12_HEAP_PROPERTIES& heapProps, 
         D3D12_HEAP_FLAGS heapFlags, uint64_t blockSize);
    ~Pool();

    HRESULT Allocate(uint64_t size, uint64_t alignment, Allocation** ppAllocation);
    void Free(Allocation* allocation);
    
    void GetStatistics(Statistics& outStats) const;
    const D3D12_HEAP_PROPERTIES& GetHeapProperties() const { return m_heapProps; }

private:
    Allocator* m_allocator;
    D3D12_HEAP_PROPERTIES m_heapProps;
    D3D12_HEAP_FLAGS m_heapFlags;
    uint64_t m_blockSize;
    
    std::vector<std::unique_ptr<MemoryBlock>> m_blocks;
    mutable std::shared_mutex m_blocksMutex;
    std::atomic<uint64_t> m_nextBlockId;

    HRESULT CreateBlock(uint64_t size, MemoryBlock** ppBlock);
};

// Allocator creation descriptor
struct AllocatorDesc {
    AllocatorFlags flags;
    ID3D12Device* device;
    uint64_t preferredBlockSize;
    const D3D12_HEAP_PROPERTIES* customHeapProperties;
    uint32_t customHeapPropertiesCount;
};

// Main allocator class
class Allocator {
public:
    static HRESULT CreateAllocator(const AllocatorDesc& desc, Allocator** ppAllocator);
    ~Allocator();

    // Resource allocation
    HRESULT CreateResource(
        const D3D12_RESOURCE_DESC* resourceDesc,
        D3D12_RESOURCE_STATES initialState,
        const D3D12_CLEAR_VALUE* optimizedClearValue,
        Allocation** ppAllocation,
        REFIID riidResource,
        void** ppvResource);

    HRESULT CreateResource2(
        const D3D12_RESOURCE_DESC1* resourceDesc,
        D3D12_RESOURCE_STATES initialState,
        const D3D12_CLEAR_VALUE* optimizedClearValue,
        Allocation** ppAllocation,
        REFIID riidResource,
        void** ppvResource);

    HRESULT AllocateMemory(
        const D3D12_RESOURCE_ALLOCATION_INFO& allocInfo,
        MemoryPoolType poolType,
        Allocation** ppAllocation);

    void FreeAllocation(Allocation* allocation);

    // Pool management
    HRESULT CreatePool(
        const D3D12_HEAP_PROPERTIES& heapProps,
        D3D12_HEAP_FLAGS heapFlags,
        uint64_t blockSize,
        Pool** ppPool);

    void DestroyPool(Pool* pool);

    // Statistics
    void GetStatistics(Statistics& outStats) const;
    void CalculateStatistics(DetailedStatistics& outStats) const;

    // Device access
    ID3D12Device* GetDevice() const { return m_device.Get(); }
    bool IsSingleThreaded() const { return m_flags & ALLOCATOR_FLAG_SINGLETHREADED; }

private:
    Allocator(const AllocatorDesc& desc);
    HRESULT Init();

    Pool* GetPool(MemoryPoolType poolType);
    HRESULT GetPoolFromHeapProperties(const D3D12_HEAP_PROPERTIES& heapProps, Pool** ppPool);

    AllocatorFlags m_flags;
    ComPtr<ID3D12Device> m_device;
    uint64_t m_preferredBlockSize;

    std::unique_ptr<Pool> m_defaultPool;
    std::unique_ptr<Pool> m_uploadPool;
    std::unique_ptr<Pool> m_readbackPool;
    std::vector<std::unique_ptr<Pool>> m_customPools;
    
    mutable std::shared_mutex m_poolsMutex;
    std::atomic<uint64_t> m_allocationCount;
};

} // namespace D3D12MA
