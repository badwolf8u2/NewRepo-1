//==============================================================================
// D3D12Minimal - Main.cpp
// A minimal D3D12 application using our custom Memory Allocator
// Target: VS 2022 | C++17 | Windows 10 SDK | x64
// Hardware: AMD FX-8350 + GTX 1050 Ti
//==============================================================================

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include <string>
#include <sstream>

// Our custom D3D12 Memory Allocator
#include "D3D12MemoryAllocator.h"

// Link required libraries
#pragma comment(lib, "d3d12.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "dxguid.lib")

using Microsoft::WRL::ComPtr;

//------------------------------------------------------------------------------
// Global Variables
//------------------------------------------------------------------------------
static const wchar_t* WINDOW_CLASS = L"D3D12MinimalClass";
static const wchar_t* WINDOW_TITLE = L"D3D12 Minimal - Custom Allocator";
static const int WINDOW_WIDTH = 800;
static const int WINDOW_HEIGHT = 600;

static HWND g_hWnd = nullptr;
static bool g_Running = true;

// D3D12 Objects
static ComPtr<IDXGIFactory4> g_Factory;
static ComPtr<IDXGIAdapter1> g_Adapter;
static ComPtr<ID3D12Device> g_Device;

// Our Custom Allocator
static D3D12MA::Allocator* g_Allocator = nullptr;
static D3D12MA::Allocation* g_TestAllocation = nullptr;
static ComPtr<ID3D12Resource> g_TestBuffer;

// Info string for display
static std::wstring g_InfoText;

//------------------------------------------------------------------------------
// Helper: Check HRESULT and show error
//------------------------------------------------------------------------------
inline bool CheckHR(HRESULT hr, const wchar_t* operation)
{
    if (FAILED(hr))
    {
        std::wstringstream ss;
        ss << L"FAILED: " << operation << L"\nHRESULT: 0x" << std::hex << hr;
        MessageBoxW(nullptr, ss.str().c_str(), L"D3D12 Error", MB_OK | MB_ICONERROR);
        return false;
    }
    return true;
}

//------------------------------------------------------------------------------
// Initialize D3D12 and Custom Allocator
//------------------------------------------------------------------------------
bool InitializeD3D12()
{
    HRESULT hr;

    // 1. Enable Debug Layer (Debug builds only)
#if defined(_DEBUG)
    {
        ComPtr<ID3D12Debug> debugController;
        if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debugController))))
        {
            debugController->EnableDebugLayer();
        }
    }
#endif

    // 2. Create DXGI Factory
    UINT dxgiFlags = 0;
#if defined(_DEBUG)
    dxgiFlags |= DXGI_CREATE_FACTORY_DEBUG;
#endif
    hr = CreateDXGIFactory2(dxgiFlags, IID_PPV_ARGS(&g_Factory));
    if (!CheckHR(hr, L"CreateDXGIFactory2")) return false;

    // 3. Find the best adapter (GPU)
    ComPtr<IDXGIAdapter1> adapter;
    UINT adapterIndex = 0;
    SIZE_T maxVideoMemory = 0;
    std::wstring adapterName;

    while (g_Factory->EnumAdapters1(adapterIndex, &adapter) != DXGI_ERROR_NOT_FOUND)
    {
        DXGI_ADAPTER_DESC1 desc;
        adapter->GetDesc1(&desc);

        // Skip software adapters
        if (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)
        {
            adapterIndex++;
            continue;
        }

        // Check if this adapter supports D3D12
        if (SUCCEEDED(D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_12_0,
                                         __uuidof(ID3D12Device), nullptr)))
        {
            // Pick the one with most video memory
            if (desc.DedicatedVideoMemory > maxVideoMemory)
            {
                maxVideoMemory = desc.DedicatedVideoMemory;
                g_Adapter = adapter;
                adapterName = desc.Description;
            }
        }
        adapterIndex++;
    }

    if (!g_Adapter)
    {
        MessageBoxW(nullptr, L"No D3D12-capable GPU found!", L"Error", MB_OK | MB_ICONERROR);
        return false;
    }

    // 4. Create D3D12 Device
    hr = D3D12CreateDevice(g_Adapter.Get(), D3D_FEATURE_LEVEL_12_0, IID_PPV_ARGS(&g_Device));
    if (!CheckHR(hr, L"D3D12CreateDevice")) return false;

    // 5. Create our Custom Allocator
    D3D12MA::AllocatorDesc allocatorDesc = {};
    allocatorDesc.flags = D3D12MA::ALLOCATOR_FLAG_NONE;
    allocatorDesc.device = g_Device.Get();
    allocatorDesc.preferredBlockSize = 64 * 1024 * 1024; // 64 MB blocks

    hr = D3D12MA::Allocator::CreateAllocator(allocatorDesc, &g_Allocator);
    if (!CheckHR(hr, L"D3D12MA::CreateAllocator")) return false;

    // 6. Test allocation - create a 1MB buffer using our allocator
    D3D12_RESOURCE_DESC bufferDesc = {};
    bufferDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    bufferDesc.Alignment = 0;
    bufferDesc.Width = 1024 * 1024; // 1 MB
    bufferDesc.Height = 1;
    bufferDesc.DepthOrArraySize = 1;
    bufferDesc.MipLevels = 1;
    bufferDesc.Format = DXGI_FORMAT_UNKNOWN;
    bufferDesc.SampleDesc.Count = 1;
    bufferDesc.SampleDesc.Quality = 0;
    bufferDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    bufferDesc.Flags = D3D12_RESOURCE_FLAG_NONE;

    hr = g_Allocator->CreateResource(
        &bufferDesc,
        D3D12_RESOURCE_STATE_COMMON,
        nullptr,
        &g_TestAllocation,
        IID_PPV_ARGS(&g_TestBuffer)
    );
    if (!CheckHR(hr, L"CreateResource (test buffer)")) return false;

    // 7. Get allocator statistics
    D3D12MA::Statistics stats = {};
    g_Allocator->GetStatistics(stats);

    // 8. Build info text
    std::wstringstream ss;
    ss << L"========================================\n";
    ss << L"   D3D12 Minimal + Custom Allocator\n";
    ss << L"========================================\n\n";
    ss << L"GPU: " << adapterName << L"\n";
    ss << L"VRAM: " << (maxVideoMemory / 1024 / 1024) << L" MB\n\n";
    ss << L"--- Allocator Status ---\n";
    ss << L"Allocator Created: OK\n";
    ss << L"Test Buffer (1MB): OK\n\n";
    ss << L"--- Allocation Info ---\n";
    ss << L"Offset: " << g_TestAllocation->GetOffset() << L" bytes\n";
    ss << L"Size: " << g_TestAllocation->GetSize() << L" bytes\n";
    ss << L"Heap: " << (g_TestAllocation->GetHeap() ? L"Valid" : L"NULL") << L"\n\n";
    ss << L"--- Pool Statistics ---\n";
    ss << L"Block Count: " << stats.blockCount << L"\n";
    ss << L"Allocation Count: " << stats.allocationCount << L"\n";
    ss << L"Block Bytes: " << stats.blockBytes << L"\n";
    ss << L"Allocation Bytes: " << stats.allocationBytes << L"\n\n";
    ss << L"========================================\n";
    ss << L"   Press ESC or close window to exit\n";
    ss << L"========================================";
    g_InfoText = ss.str();

    return true;
}

//------------------------------------------------------------------------------
// Cleanup
//------------------------------------------------------------------------------
void Cleanup()
{
    // Release in reverse order!
    if (g_TestAllocation)
    {
        g_Allocator->FreeAllocation(g_TestAllocation);
        g_TestAllocation = nullptr;
    }
    g_TestBuffer.Reset();

    if (g_Allocator)
    {
        delete g_Allocator;
        g_Allocator = nullptr;
    }

    g_Device.Reset();
    g_Adapter.Reset();
    g_Factory.Reset();
}

//------------------------------------------------------------------------------
// Window Procedure
//------------------------------------------------------------------------------
LRESULT CALLBACK WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg)
    {
    case WM_PAINT:
    {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hWnd, &ps);

        // Fill background with dark color
        RECT rc;
        GetClientRect(hWnd, &rc);
        HBRUSH brush = CreateSolidBrush(RGB(20, 20, 30));
        FillRect(hdc, &rc, brush);
        DeleteObject(brush);

        // Set up text
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, RGB(50, 255, 50)); // Bright green text

        // Create a nice font
        HFONT hFont = CreateFontW(
            18,                        // Height
            0,                         // Width
            0,                         // Escapement
            0,                         // Orientation
            FW_NORMAL,                 // Weight
            FALSE,                     // Italic
            FALSE,                     // Underline
            FALSE,                     // StrikeOut
            DEFAULT_CHARSET,           // CharSet
            OUT_DEFAULT_PRECIS,        // OutPrecision
            CLIP_DEFAULT_PRECIS,       // ClipPrecision
            CLEARTYPE_QUALITY,         // Quality
            FIXED_PITCH | FF_MODERN,   // PitchAndFamily
            L"Consolas"                // Face Name
        );
        HFONT hOldFont = (HFONT)SelectObject(hdc, hFont);

        // Draw text
        RECT textRect = { 20, 20, rc.right - 20, rc.bottom - 20 };
        DrawTextW(hdc, g_InfoText.c_str(), -1, &textRect, DT_LEFT | DT_TOP);

        // Cleanup
        SelectObject(hdc, hOldFont);
        DeleteObject(hFont);

        EndPaint(hWnd, &ps);
        return 0;
    }

    case WM_KEYDOWN:
        if (wParam == VK_ESCAPE)
        {
            g_Running = false;
            PostQuitMessage(0);
        }
        return 0;

    case WM_DESTROY:
        g_Running = false;
        PostQuitMessage(0);
        return 0;

    default:
        return DefWindowProcW(hWnd, msg, wParam, lParam);
    }
}

//------------------------------------------------------------------------------
// Create Window
//------------------------------------------------------------------------------
bool CreateAppWindow(HINSTANCE hInstance)
{
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(WNDCLASSEXW);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInstance;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.lpszClassName = WINDOW_CLASS;

    if (!RegisterClassExW(&wc))
    {
        MessageBoxW(nullptr, L"Failed to register window class!", L"Error", MB_OK | MB_ICONERROR);
        return false;
    }

    // Calculate window size to get desired client area
    RECT wr = { 0, 0, WINDOW_WIDTH, WINDOW_HEIGHT };
    AdjustWindowRect(&wr, WS_OVERLAPPEDWINDOW, FALSE);

    g_hWnd = CreateWindowExW(
        0,
        WINDOW_CLASS,
        WINDOW_TITLE,
        WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT, CW_USEDEFAULT,
        wr.right - wr.left,
        wr.bottom - wr.top,
        nullptr,
        nullptr,
        hInstance,
        nullptr
    );

    if (!g_hWnd)
    {
        MessageBoxW(nullptr, L"Failed to create window!", L"Error", MB_OK | MB_ICONERROR);
        return false;
    }

    ShowWindow(g_hWnd, SW_SHOW);
    UpdateWindow(g_hWnd);
    return true;
}

//------------------------------------------------------------------------------
// WinMain Entry Point
//------------------------------------------------------------------------------
int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, LPWSTR lpCmdLine, int nCmdShow)
{
    // Suppress unused parameter warnings
    (void)hPrevInstance;
    (void)lpCmdLine;
    (void)nCmdShow;

    // Initialize D3D12 and our allocator
    if (!InitializeD3D12())
    {
        Cleanup();
        return 1;
    }

    // Create window
    if (!CreateAppWindow(hInstance))
    {
        Cleanup();
        return 1;
    }

    // Message loop
    MSG msg = {};
    while (g_Running)
    {
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
        {
            if (msg.message == WM_QUIT)
            {
                g_Running = false;
                break;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }

        // Could add rendering here later
        Sleep(16); // ~60 FPS idle
    }

    // Cleanup
    Cleanup();

    return 0;
}
