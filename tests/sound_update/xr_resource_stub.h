#pragma once
struct xr_resource { std::atomic<u32> ref_count{0}; xr_resource() {} xr_resource(const xr_resource&) {} virtual ~xr_resource() {} };
template <class T> struct resptr_base
{
	T* p_ = nullptr;
	void _set(T* r) { if (r) ++r->ref_count; T* old = p_; if (old && --old->ref_count == 0) { p_ = r; delete old; } else p_ = r; }
	T* _get() const { return p_; }
};
template <class T, class C> struct resptr_core : C
{
	resptr_core(T* p = nullptr) { this->_set(p); }
	resptr_core(const resptr_core& r) { this->_set(r.p_); }
	~resptr_core() { this->_set(nullptr); }
	resptr_core& operator=(const resptr_core& r) { this->_set(r.p_); return *this; }
	T* operator->() const { return this->p_; }
	T& operator*() const { return *this->p_; }
	explicit operator bool() const { return this->p_; }
	bool operator!() const { return !this->p_; }
	bool operator==(const resptr_core& r) const { return this->p_ == r.p_; }
};
