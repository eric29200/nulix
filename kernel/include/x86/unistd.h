#ifndef _X86_UNISTD_H_
#define _X86_UNISTD_H_

#ifdef __x86_64__
#include <x86/unistd_64.h>
#else
#include <x86/unistd_32.h>
#endif

#endif