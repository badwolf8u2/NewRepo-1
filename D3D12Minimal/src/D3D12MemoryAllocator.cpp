//==============================================================================
// D3D12MemoryAllocator.cpp
// Implementation of custom D3D12 Memory Allocator
// Optimized for AMD FX-8350 8-Core | VS 2022 | C++17
//==============================================================================

#include "D3D12MemoryAllocator.h"
#include <algorithm>
#include <cassert>

namespace D3D12MA {

//==============================================================================
// MemoryBlock Implementation
//==============================================================================

MemoryBlock::MemoryBlock(ComPtr<ID3D12Heap> heap, uint64_t size, uint64_t id)
    : m_heap(std::move(heap))
    , m_size(size)
    , m_freeSize(size)
    , m_id(id)
{
    // Initially, the entire block is free
    m_freeBlocks.push_back({ 0, size });
}

MemoryBlock::~MemoryBlock()
{
    // Heap will be released by ComPtr
}

bool MemoryBlock::Allocate(uint64_t size, uint64_t alignment, uint64_t& outOffset)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    // Find a free block that fits
    for (auto it = m_freeBlocks.begin(); it != m_freeBlocks.end(); ++it)
    {
        // Calculate aligned offset
        uint64_t alignedOffset = (it->offset + alignment - 1) & ~(alignment - 1);
        uint64_t padding = alignedOffset - it->offset;
        uint64_t totalNeeded = padding + size;

        if (it->size >= totalNeeded)
        {
            outOffset = alignedOffset;

            // Update free block
            if (padding > 0)
            {
                // Keep the padding as a free block
                FreeBlock paddingBlock = { it->offset, padding };
                it->offset = alignedOffset + size;
                it->size -= totalNeeded;
                
                if (it->size == 0)
                {
                    it = m_freeBlocks.erase(it);
                }
                
                // Insert padding block
                m_freeBlocks.insert(it, paddingBlock);
            }
            else
            {
                it->offset += size;
                it->size -= size;
                
                if (it->size == 0)
                {
                    m_freeBlocks.erase(it);
                }
            }

            m_freeSize -= size;
            return true;
        }
    }

    return false;
}

void MemoryBlock::Free(uint64_t offset, uint64_t size)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    // Insert the free block in sorted order
    FreeBlock newBlock = { offset, size };
    
    auto it = std::lower_bound(m_freeBlocks.begin(), m_freeBlocks.end(), newBlock,
        [](const FreeBlock& a, const FreeBlock& b) { return a.offset < b.offset; });
    
    m_freeBlocks.insert(it, newBlock);
    m_freeSize += size;

    CoalesceFreeBlocks();
}

void MemoryBlock::CoalesceFreeBlocks()
{
    if (m_freeBlocks.size() < 2) return;

    for (size_t i = 0; i < m_freeBlocks.size() - 1; )
    {
        FreeBlock& current = m_freeBlocks[i];
        FreeBlock& next = m_freeBlocks[i + 1];

        if (current.offset + current.size == next.offset)
        {
            // Merge blocks
            current.size += next.size;
            m_freeBlocks.erase(m_freeBlocks.begin() + i + 1);
        }
        else
        {
            ++i;
        }
    }
}

//==============================================================================
// Allocation Implementation
//==============================================================================

Allocation::Allocation(MemoryBlock* block, uint64_t offset, uint64_t size, AllocationType type)
    : m_block(block)
    , m_offset(offset)
    , m_size(size)
    , m_type(type)
    , m_mappedData(nullptr)
    , m_mapCount(0)
{
}

Allocation::~Allocation()
{
    assert(m_mapCount == 0 && "Allocation destroyed while still mapped!");
}

void Allocation::GetInfo(AllocationInfo& outInfo) const
{
    outInfo.offset = m_offset;
    outInfo.size = m_size;
    outInfo.mappedData = m_mappedData;
    outInfo.heap = m_block ? m_block->GetHeap() : nullptr;
    outInfo.type = m_type;
}

ID3D12Heap* Allocation::GetHeap() const
{
    return m_block ? m_block->GetHeap() : nullptr;
}

HRESULT Allocation::Map(uint32_t subresource, const D3D12_RANGE* readRange, void** ppData)
{
    (void)subresource;
    (void)readRange;
    
    // For placed resources, mapping is done on the resource, not the heap
    // This is a simplified implementation
    if (ppData)
    {
        *ppData = nullptr;
    }
    m_mapCount++;
    return S_OK;
}

void Allocation::Unmap(uint32_t subresource, const D3D12_RANGE* writtenRange)
{
    (void)subresource;
    (void)writtenRange;
    
    if (m_mapCount > 0)
    {
        m_mapCount--;
    }
}

//==============================================================================
// Pool Implementation
//==============================================================================

Pool::Pool(Allocator* allocator, const D3D12_HEAP_PROPERTIES& heapProps,
           D3D12_HEAP_FLAGS heapFlags, uint64_t blockSize)
    : m_allocator(allocator)
    , m_heapProps(heapProps)
    , m_heapFlags(heapFlags)
    , m_blockSize(blockSize)
    , m_nextBlockId(0)
{
}

Pool::~Pool()
{
    std::unique_lock<std::shared_mutex> lock(m_blocksMutex);
    m_blocks.clear();
}

HRESULT Pool::CreateBlock(uint64_t size, MemoryBlock** ppBlock)
{
    D3D12_HEAP_DESC heapDesc = {};
    heapDesc.SizeInBytes = size;
    heapDesc.Properties = m_heapProps;
    heapDesc.Alignment = D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT;
    heapDesc.Flags = m_heapFlags;

    ComPtr<ID3D12Heap> heap;
    HRESULT hr = m_allocator->GetDevice()->CreateHeap(&heapDesc, IID_PPV_ARGS(&heap));
    if (FAILED(hr))
    {
        return hr;
    }

    uint64_t blockId = m_nextBlockId++;
    auto block = std::make_unique<MemoryBlock>(std::move(heap), size, blockId);
    *ppBlock = block.get();

    std::unique_lock<std::shared_mutex> lock(m_blocksMutex);
    m_blocks.push_back(std::move(block));

    return S_OK;
}

HRESULT Pool::Allocate(uint64_t size, uint64_t alignment, Allocation** ppAllocation)
{
    if (alignment == 0)
    {
        alignment = D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT;
    }

    // Try to allocate from existing blocks
    {
        std::shared_lock<std::shared_mutex> lock(m_blocksMutex);
        for (auto& block : m_blocks)
        {
            uint64_t offset;
            if (block->Allocate(size, alignment, offset))
            {
                *ppAllocation = new Allocation(block.get(), offset, size, AllocationType::PLACED);
                return S_OK;
            }
        }
    }

    // Need to create a new block
    uint64_t blockSize = (std::max)(m_blockSize, size);
    MemoryBlock* newBlock = nullptr;
    HRESULT hr = CreateBlock(blockSize, &newBlock);
    if (FAILED(hr))
    {
        return hr;
    }

    uint64_t offset;
    if (newBlock->Allocate(size, alignment, offset))
    {
        *ppAllocation = new Allocation(newBlock, offset, size, AllocationType::PLACED);
        return S_OK;
    }

    return E_FAIL;
}

void Pool::Free(Allocation* allocation)
{
    if (!allocation) return;

    // Find the block and free the memory
    std::shared_lock<std::shared_mutex> lock(m_blocksMutex);
    for (auto& block : m_blocks)
    {
        if (block->GetHeap() == allocation->GetHeap())
        {
            block->Free(allocation->GetOffset(), allocation->GetSize());
            break;
        }
    }

    delete allocation;
}

void Pool::GetStatistics(Statistics& outStats) const
{
    outStats = {};
    
    std::shared_lock<std::shared_mutex> lock(m_blocksMutex);
    outStats.blockCount = static_cast<uint32_t>(m_blocks.size());
    
    for (const auto& block : m_blocks)
    {
        outStats.blockBytes += block->GetSize();
        outStats.allocationBytes += block->GetSize() - block->GetFreeSize();
    }
}

//==============================================================================
// Allocator Implementation
//==============================================================================

HRESULT Allocator::CreateAllocator(const AllocatorDesc& desc, Allocator** ppAllocator)
{
    if (!desc.device || !ppAllocator)
    {
        return E_INVALIDARG;
    }

    Allocator* allocator = new Allocator(desc);
    HRESULT hr = allocator->Init();
    if (FAILED(hr))
    {
        delete allocator;
        return hr;
    }

    *ppAllocator = allocator;
    return S_OK;
}

Allocator::Allocator(const AllocatorDesc& desc)
    : m_flags(desc.flags)
    , m_preferredBlockSize(desc.preferredBlockSize > 0 ? desc.preferredBlockSize : 64 * 1024 * 1024) // 64MB default
    , m_allocationCount(0)
{
    m_device = desc.device;
}

Allocator::~Allocator()
{
    std::unique_lock<std::shared_mutex> lock(m_poolsMutex);
    m_customPools.clear();
    m_readbackPool.reset();
    m_uploadPool.reset();
    m_defaultPool.reset();
}

HRESULT Allocator::Init()
{
    // Create default pools for each heap type
    D3D12_HEAP_PROPERTIES defaultHeapProps = {};
    defaultHeapProps.Type = D3D12_HEAP_TYPE_DEFAULT;
    defaultHeapProps.CPUPageProperty = D3D12_CPU_PAGE_PROPERTY_UNKNOWN;
    defaultHeapProps.MemoryPoolPreference = D3D12_MEMORY_POOL_UNKNOWN;
    defaultHeapProps.CreationNodeMask = 1;
    defaultHeapProps.VisibleNodeMask = 1;

    D3D12_HEAP_PROPERTIES uploadHeapProps = defaultHeapProps;
    uploadHeapProps.Type = D3D12_HEAP_TYPE_UPLOAD;

    D3D12_HEAP_PROPERTIES readbackHeapProps = defaultHeapProps;
    readbackHeapProps.Type = D3D12_HEAP_TYPE_READBACK;

    D3D12_HEAP_FLAGS heapFlags = D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS;

    m_defaultPool = std::make_unique<Pool>(this, defaultHeapProps, heapFlags, m_preferredBlockSize);
    m_uploadPool = std::make_unique<Pool>(this, uploadHeapProps, heapFlags, m_preferredBlockSize);
    m_readbackPool = std::make_unique<Pool>(this, readbackHeapProps, heapFlags, m_preferredBlockSize);

    return S_OK;
}

Pool* Allocator::GetPool(MemoryPoolType poolType)
{
    switch (poolType)
    {
    case MemoryPoolType::DEFAULT:
        return m_defaultPool.get();
    case MemoryPoolType::UPLOAD:
        return m_uploadPool.get();
    case MemoryPoolType::READBACK:
        return m_readbackPool.get();
    default:
        return nullptr;
    }
}

HRESULT Allocator::GetPoolFromHeapProperties(const D3D12_HEAP_PROPERTIES& heapProps, Pool** ppPool)
{
    switch (heapProps.Type)
    {
    case D3D12_HEAP_TYPE_DEFAULT:
        *ppPool = m_defaultPool.get();
        return S_OK;
    case D3D12_HEAP_TYPE_UPLOAD:
        *ppPool = m_uploadPool.get();
        return S_OK;
    case D3D12_HEAP_TYPE_READBACK:
        *ppPool = m_readbackPool.get();
        return S_OK;
    default:
        *ppPool = nullptr;
        return E_INVALIDARG;
    }
}

HRESULT Allocator::CreateResource(
    const D3D12_RESOURCE_DESC* resourceDesc,
    D3D12_RESOURCE_STATES initialState,
    const D3D12_CLEAR_VALUE* optimizedClearValue,
    Allocation** ppAllocation,
    REFIID riidResource,
    void** ppvResource)
{
    if (!resourceDesc || !ppAllocation || !ppvResource)
    {
        return E_INVALIDARG;
    }

    // Get allocation info
    D3D12_RESOURCE_ALLOCATION_INFO allocInfo = m_device->GetResourceAllocationInfo(0, 1, resourceDesc);
    if (allocInfo.SizeInBytes == UINT64_MAX)
    {
        return E_INVALIDARG;
    }

    // Determine which pool to use based on initial state
    MemoryPoolType poolType = MemoryPoolType::DEFAULT;
    if (initialState == D3D12_RESOURCE_STATE_GENERIC_READ)
    {
        poolType = MemoryPoolType::UPLOAD;
    }
    else if (initialState == D3D12_RESOURCE_STATE_COPY_DEST && 
             resourceDesc->Dimension == D3D12_RESOURCE_DIMENSION_BUFFER)
    {
        // Could be readback, but default to DEFAULT for buffers
        poolType = MemoryPoolType::DEFAULT;
    }

    Pool* pool = GetPool(poolType);
    if (!pool)
    {
        return E_FAIL;
    }

    // Allocate memory
    Allocation* allocation = nullptr;
    HRESULT hr = pool->Allocate(allocInfo.SizeInBytes, allocInfo.Alignment, &allocation);
    if (FAILED(hr))
    {
        return hr;
    }

    // Create placed resource
    ComPtr<ID3D12Resource> resource;
    hr = m_device->CreatePlacedResource(
        allocation->GetHeap(),
        allocation->GetOffset(),
        resourceDesc,
        initialState,
        optimizedClearValue,
        riidResource,
        ppvResource);

    if (FAILED(hr))
    {
        pool->Free(allocation);
        return hr;
    }

    *ppAllocation = allocation;
    m_allocationCount++;
    return S_OK;
}

HRESULT Allocator::CreateResource2(
    const D3D12_RESOURCE_DESC1* resourceDesc,
    D3D12_RESOURCE_STATES initialState,
    const D3D12_CLEAR_VALUE* optimizedClearValue,
    Allocation** ppAllocation,
    REFIID riidResource,
    void** ppvResource)
{
    // Convert to D3D12_RESOURCE_DESC and call CreateResource
    D3D12_RESOURCE_DESC desc = {};
    desc.Dimension = resourceDesc->Dimension;
    desc.Alignment = resourceDesc->Alignment;
    desc.Width = resourceDesc->Width;
    desc.Height = resourceDesc->Height;
    desc.DepthOrArraySize = resourceDesc->DepthOrArraySize;
    desc.MipLevels = resourceDesc->MipLevels;
    desc.Format = resourceDesc->Format;
    desc.SampleDesc = resourceDesc->SampleDesc;
    desc.Layout = resourceDesc->Layout;
    desc.Flags = resourceDesc->Flags;

    return CreateResource(&desc, initialState, optimizedClearValue, ppAllocation, riidResource, ppvResource);
}

HRESULT Allocator::AllocateMemory(
    const D3D12_RESOURCE_ALLOCATION_INFO& allocInfo,
    MemoryPoolType poolType,
    Allocation** ppAllocation)
{
    Pool* pool = GetPool(poolType);
    if (!pool)
    {
        return E_INVALIDARG;
    }

    HRESULT hr = pool->Allocate(allocInfo.SizeInBytes, allocInfo.Alignment, ppAllocation);
    if (SUCCEEDED(hr))
    {
        m_allocationCount++;
    }
    return hr;
}

void Allocator::FreeAllocation(Allocation* allocation)
{
    if (!allocation) return;

    // Find the pool this allocation belongs to
    ID3D12Heap* heap = allocation->GetHeap();
    if (!heap) return;

    D3D12_HEAP_DESC heapDesc = heap->GetDesc();
    Pool* pool = nullptr;
    GetPoolFromHeapProperties(heapDesc.Properties, &pool);

    if (pool)
    {
        pool->Free(allocation);
        m_allocationCount--;
    }
}

HRESULT Allocator::CreatePool(
    const D3D12_HEAP_PROPERTIES& heapProps,
    D3D12_HEAP_FLAGS heapFlags,
    uint64_t blockSize,
    Pool** ppPool)
{
    auto pool = std::make_unique<Pool>(this, heapProps, heapFlags, 
                                        blockSize > 0 ? blockSize : m_preferredBlockSize);
    *ppPool = pool.get();

    std::unique_lock<std::shared_mutex> lock(m_poolsMutex);
    m_customPools.push_back(std::move(pool));

    return S_OK;
}

void Allocator::DestroyPool(Pool* pool)
{
    std::unique_lock<std::shared_mutex> lock(m_poolsMutex);
    
    auto it = std::find_if(m_customPools.begin(), m_customPools.end(),
        [pool](const std::unique_ptr<Pool>& p) { return p.get() == pool; });
    
    if (it != m_customPools.end())
    {
        m_customPools.erase(it);
    }
}

void Allocator::GetStatistics(Statistics& outStats) const
{
    outStats = {};
    
    Statistics poolStats;
    
    if (m_defaultPool)
    {
        m_defaultPool->GetStatistics(poolStats);
        outStats.blockCount += poolStats.blockCount;
        outStats.blockBytes += poolStats.blockBytes;
        outStats.allocationBytes += poolStats.allocationBytes;
    }
    
    if (m_uploadPool)
    {
        m_uploadPool->GetStatistics(poolStats);
        outStats.blockCount += poolStats.blockCount;
        outStats.blockBytes += poolStats.blockBytes;
        outStats.allocationBytes += poolStats.allocationBytes;
    }
    
    if (m_readbackPool)
    {
        m_readbackPool->GetStatistics(poolStats);
        outStats.blockCount += poolStats.blockCount;
        outStats.blockBytes += poolStats.blockBytes;
        outStats.allocationBytes += poolStats.allocationBytes;
    }

    outStats.allocationCount = static_cast<uint32_t>(m_allocationCount.load());
}

void Allocator::CalculateStatistics(DetailedStatistics& outStats) const
{
    GetStatistics(outStats.stats);
    
    // Simplified - detailed stats would require more tracking
    outStats.unusedRangeCount = 0;
    outStats.allocationSizeMin = 0;
    outStats.allocationSizeMax = 0;
    outStats.unusedRangeSizeMin = 0;
    outStats.unusedRangeSizeMax = 0;
}

} // namespace D3D12MA
