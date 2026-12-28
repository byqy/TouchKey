#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <objbase.h>

#include <utility>

namespace touchkey {

class ScopedHandle {
public:
    ScopedHandle() = default;
    explicit ScopedHandle(HANDLE h) : h_(h) {}
    ~ScopedHandle() { Reset(); }

    ScopedHandle(const ScopedHandle&) = delete;
    ScopedHandle& operator=(const ScopedHandle&) = delete;

    ScopedHandle(ScopedHandle&& other) noexcept : h_(other.Release()) {}
    ScopedHandle& operator=(ScopedHandle&& other) noexcept {
        if (this != &other) {
            Reset(other.Release());
        }
        return *this;
    }

    HANDLE Get() const { return h_; }
    bool Valid() const { return h_ != nullptr && h_ != INVALID_HANDLE_VALUE; }
    explicit operator bool() const { return Valid(); }

    HANDLE Release() {
        HANDLE tmp = h_;
        h_ = nullptr;
        return tmp;
    }

    void Reset(HANDLE h = nullptr) {
        if (Valid() && h_ != h) {
            CloseHandle(h_);
        }
        h_ = h;
    }

private:
    HANDLE h_ = nullptr;
};

template <typename T>
class ScopedGdiObj {
public:
    ScopedGdiObj() = default;
    explicit ScopedGdiObj(T obj) : obj_(obj) {}
    ~ScopedGdiObj() { Reset(); }

    ScopedGdiObj(const ScopedGdiObj&) = delete;
    ScopedGdiObj& operator=(const ScopedGdiObj&) = delete;

    ScopedGdiObj(ScopedGdiObj&& other) noexcept : obj_(other.Release()) {}
    ScopedGdiObj& operator=(ScopedGdiObj&& other) noexcept {
        if (this != &other) {
            Reset(other.Release());
        }
        return *this;
    }

    T Get() const { return obj_; }
    explicit operator bool() const { return obj_ != nullptr; }

    T Release() {
        T tmp = obj_;
        obj_ = nullptr;
        return tmp;
    }

    void Reset(T obj = nullptr) {
        if (obj_ != nullptr && obj_ != obj) {
            DeleteObject(obj_);
        }
        obj_ = obj;
    }

private:
    T obj_ = nullptr;
};

class ScopedDc {
public:
    ScopedDc() = default;
    explicit ScopedDc(HDC dc) : dc_(dc) {}
    ~ScopedDc() { Reset(); }

    ScopedDc(const ScopedDc&) = delete;
    ScopedDc& operator=(const ScopedDc&) = delete;

    HDC Get() const { return dc_; }
    explicit operator bool() const { return dc_ != nullptr; }

    void Reset(HDC dc = nullptr) {
        if (dc_ != nullptr && dc_ != dc) {
            DeleteDC(dc_);
        }
        dc_ = dc;
    }

private:
    HDC dc_ = nullptr;
};

class ScopedReleaseDc {
public:
    ScopedReleaseDc(HWND hwnd, HDC dc) : hwnd_(hwnd), dc_(dc) {}
    ~ScopedReleaseDc() {
        if (dc_) {
            ReleaseDC(hwnd_, dc_);
        }
    }

    ScopedReleaseDc(const ScopedReleaseDc&) = delete;
    ScopedReleaseDc& operator=(const ScopedReleaseDc&) = delete;

    HDC Get() const { return dc_; }
    explicit operator bool() const { return dc_ != nullptr; }

private:
    HWND hwnd_ = nullptr;
    HDC dc_ = nullptr;
};

class ScopedComInit {
public:
    explicit ScopedComInit(DWORD coInit = COINIT_APARTMENTTHREADED) {
        hr_ = CoInitializeEx(nullptr, coInit);
        needUninit_ = SUCCEEDED(hr_);
    }
    ~ScopedComInit() {
        if (needUninit_) {
            CoUninitialize();
        }
    }

    ScopedComInit(const ScopedComInit&) = delete;
    ScopedComInit& operator=(const ScopedComInit&) = delete;

    HRESULT Result() const { return hr_; }
    bool Succeeded() const { return SUCCEEDED(hr_); }

private:
    HRESULT hr_ = E_FAIL;
    bool needUninit_ = false;
};

template <typename T>
class ComPtr {
public:
    ComPtr() = default;
    explicit ComPtr(T* ptr) : ptr_(ptr) {}
    ~ComPtr() { Reset(); }

    ComPtr(const ComPtr&) = delete;
    ComPtr& operator=(const ComPtr&) = delete;

    ComPtr(ComPtr&& other) noexcept : ptr_(other.Release()) {}
    ComPtr& operator=(ComPtr&& other) noexcept {
        if (this != &other) {
            Reset(other.Release());
        }
        return *this;
    }

    T* Get() const { return ptr_; }
    T* operator->() const { return ptr_; }
    T** Put() {
        Reset();
        return &ptr_;
    }
    explicit operator bool() const { return ptr_ != nullptr; }

    T* Release() {
        T* tmp = ptr_;
        ptr_ = nullptr;
        return tmp;
    }

    void Reset(T* ptr = nullptr) {
        if (ptr_ != nullptr && ptr_ != ptr) {
            ptr_->Release();
        }
        ptr_ = ptr;
    }

private:
    T* ptr_ = nullptr;
};

} // namespace touchkey
