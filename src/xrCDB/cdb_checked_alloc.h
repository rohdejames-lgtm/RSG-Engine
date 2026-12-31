#pragma once
#include <new>

// Used only with CDB objects whose constructors do not allocate.
template<class T> T* cdb_create_checked()
{
	T* storage = CALLOC(T, 1);
	return storage ? new (storage) T() : nullptr;
}
