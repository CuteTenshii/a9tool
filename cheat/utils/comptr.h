#pragma once
#include <unknwn.h>

// Minimal COM smart pointer — avoids the wrl/client.h dependency that is
// unreliable under MinGW cross-compilation.
template<typename T>
class ComPtr {
    T* p_ = nullptr;

    void release() noexcept { if (p_) { p_->Release(); p_ = nullptr; } }
public:
    ComPtr() = default;
    ComPtr(const ComPtr&) = delete;
    ComPtr& operator=(const ComPtr&) = delete;

    ComPtr(ComPtr&& o) noexcept : p_(o.p_) { o.p_ = nullptr; }
    ComPtr& operator=(ComPtr&& o) noexcept {
        release(); p_ = o.p_; o.p_ = nullptr; return *this;
    }
    ComPtr& operator=(T* p) noexcept {
        if (p_ != p) {
            release();
            p_ = p;
            if (p_) p_->AddRef();
        }
        return *this;
    }

    ~ComPtr() { release(); }

    T*  Get()           const noexcept { return p_; }
    T** GetAddressOf()        noexcept { return &p_; }
    T** operator&()           noexcept { return &p_; }
    T*  operator->()    const noexcept { return p_; }
    explicit operator bool()  const noexcept { return p_ != nullptr; }

    void Reset() noexcept { release(); }

    template<typename U>
    HRESULT As(ComPtr<U>* out) const {
        return p_->QueryInterface(__uuidof(U),
                                  reinterpret_cast<void**>(out->GetAddressOf()));
    }
};
