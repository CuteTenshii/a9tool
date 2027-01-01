#pragma once

// Passed to the DLL as is: the same layout as hook::d3d12::VtableHints.
struct VtableHints {
    void* present;        // IDXGISwapChain::Present        [slot  8]
    void* resize_buffers; // IDXGISwapChain::ResizeBuffers  [slot 13]
    void* exec_cmd_lists; // ID3D12CommandQueue::ExecuteCommandLists [slot 10]
};

// Creates a throwaway D3D12 device in this process to read the addresses from. They are only
// valid here. False (with the failing step logged) when no adapter worked.
bool find_vtable_hints(VtableHints* out);
