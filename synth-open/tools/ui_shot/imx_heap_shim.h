// Force included into the firmware objects of the PLATFORM=IMX sims that call malloc / free directly (Makefile: synth-open/plug_host.cpp,
// the master insert host's hostAlloc). Host only, NOT firmware. On the unit those calls take the image's malloc (the DTCM heap and its
// guard), so here they go to the IMX heap model (host_heapmodel.cpp -> host_imxheap.cpp) as the core's operator new does.
#pragma once
#include <stdlib.h>
#ifdef __cplusplus
#include <cstdlib>
extern "C++" {
void* hostHeapAllocate(size_t size);
void hostHeapRelease(void* p);
}
#define malloc(n) hostHeapAllocate(n)
#define free(p) hostHeapRelease(p)
#endif
