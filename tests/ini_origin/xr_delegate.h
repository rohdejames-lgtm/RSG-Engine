#pragma once
template <typename F> struct xr_delegate { xr_delegate(void* = nullptr) {} explicit operator bool() const { return false; } bool operator!() const { return true; } bool operator()(LPCSTR) { return true; } };
