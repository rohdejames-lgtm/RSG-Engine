#ifndef _XR_POOL_H
#define _XR_POOL_H

// В сталкере x64 беда с luajit`ом - из-за того, что луаджит непременно требуется память из младших адресов,
// на больших локациях луаджит не может выделить память, так как она уже занята под другие ресурсы игры.
// Как вариант попробую выделить большой кусок памяти(128МБ) в начале игры и буду его потихоньку выдавать луаджиту

void XR_INIT();
void* XR_MMAP(size_t size);
void XR_DESTROY(void* p, size_t size);

void XR_EARLY_INIT();

/* Script workers (lua_workers). A thread that called XR_WORKER_THREAD(1) takes
** script memory from the small worker arena, never from the game's. */
void XR_WORKER_THREAD(int on);
/* Size of the worker arena in KB, 0 when it could not be reserved */
int XR_WORKER_ARENA_KB(int* used_kb);

#endif