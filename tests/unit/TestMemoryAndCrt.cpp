// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Kirill Sorudeykin

//---------------------------------
// Architectural Layer: Memory Allocator & Zero-CRT Stub Unit Tests
// Purpose: Verifies guarded malloc/realloc/new/delete alignment and freestanding string/memory/mutex helpers.

#include "UnitTestHarness.hpp"
#include <new>

extern "C"
{
    void* malloc(size_t Size);

    void free(void* Ptr);

    void* realloc(void* Ptr, size_t NewSize);

    void* memset(void* Dest, int Value, size_t Count);

    void* memcpy(void* Dest, const void* Src, size_t Count);

    int memcmp(const void* Left, const void* Right, size_t Count);

    size_t strlen(const char* Str);

    int strcmp(const char* Left, const char* Right);

    int strncmp(const char* Left, const char* Right, size_t MaxCount);

    const char* strchr(const char* Str, int Character);

    unsigned long strtoul(const char* Str, char** EndPtr, int Base);

    int pthread_mutex_init(void* Mutex, const void* Attr);

    int pthread_mutex_lock(void* Mutex);

    int pthread_mutex_unlock(void* Mutex);
}

namespace
{
// Test payload struct verifying guarded operator new/delete alignment and field layout
struct SampleObject
{
    uint64_t A; // 64-bit sentinel field verifying alignment and payload preservation
    uint32_t B; // 32-bit field verified across scalar and array operator new/delete
};

//---------------------------------
// Verifies guarded malloc() 16-byte alignment, payload integrity, and zero-byte allocations
void TestMallocAlignmentAndZeroSize(UnitTestStats* Stats, ConsoleLogger* Logger)
{
    void* PtrA = malloc(37); // First test allocation pointer verified for 16-byte alignment
    void* PtrB = malloc(0);  // Zero-byte test allocation pointer verified for 16-byte alignment

    UT_CHECK(Stats, Logger, PtrA != nullptr);
    UT_CHECK(Stats, Logger, PtrB != nullptr);

    UT_EQ(Stats, Logger, reinterpret_cast<uintptr_t>(PtrA) & 15ULL, 0ULL);
    UT_EQ(Stats, Logger, reinterpret_cast<uintptr_t>(PtrB) & 15ULL, 0ULL);

    uint8_t* Bytes = static_cast<uint8_t*>(PtrA); // Byte size of  buffer or structure

    for (uint32_t i = 0; i < 37; i++) // Grid column or primary loop iteration index
    {
        Bytes[i] = static_cast<uint8_t>(i + 1U);
    }

    UT_EQ(Stats, Logger, Bytes[36], 37ULL);

    free(PtrA);
    free(PtrB);
    free(nullptr);
}

//---------------------------------
// Verifies guarded realloc() data preservation when growing, shrinking, or freeing blocks
void TestReallocGrowAndShrink(UnitTestStats* Stats, ConsoleLogger* Logger)
{
    uint8_t* Buf = static_cast<uint8_t*>(realloc(nullptr, 32)); // Dynamically reallocated test buffer pointer

    UT_CHECK(Stats, Logger, Buf != nullptr);

    for (uint32_t i = 0; i < 32; i++) // Grid column or primary loop iteration index
    {
        Buf[i] = static_cast<uint8_t>(0xA0U + i);
    }

    Buf = static_cast<uint8_t*>(realloc(Buf, 128));
    UT_CHECK(Stats, Logger, Buf != nullptr);

    UT_EQ(Stats, Logger, Buf[0], 0xA0ULL);
    UT_EQ(Stats, Logger, Buf[31], 0xBFULL);

    Buf = static_cast<uint8_t*>(realloc(Buf, 16));
    UT_CHECK(Stats, Logger, Buf != nullptr);

    UT_EQ(Stats, Logger, Buf[15], 0xAFULL);

    void* NullRes = realloc(Buf, 0); // Null pointer returned when reallocating buffer to 0 bytes

    UT_CHECK(Stats, Logger, NullRes == nullptr);
}

//---------------------------------
// Verifies overloaded global C++ operator new/new[] and delete/delete[] (including nothrow)
void TestGlobalNewAndDelete(UnitTestStats* Stats, ConsoleLogger* Logger)
{
    SampleObject* Obj = new SampleObject{0x123456789ABCDEF0ULL, 42U}; // Single SampleObject allocated via overloaded global operator new

    UT_CHECK(Stats, Logger, Obj != nullptr);

    UT_EQ(Stats, Logger, Obj->A, 0x123456789ABCDEF0ULL);
    UT_EQ(Stats, Logger, Obj->B, 42ULL);
    delete Obj;

    SampleObject* Arr = new (std::nothrow) SampleObject[4]; // 4-element SampleObject array allocated via nothrow operator new

    UT_CHECK(Stats, Logger, Arr != nullptr);
    Arr[3].B = 99U;
    UT_EQ(Stats, Logger, Arr[3].B, 99ULL);
    delete[] Arr;
}

//---------------------------------
// Verifies freestanding Zero-CRT memset, memcpy, and memcmp implementations
void TestMemoryPrimitives(UnitTestStats* Stats, ConsoleLogger* Logger)
{
    uint8_t BufA[32]; // 32-byte source buffer initialized with 0x5A via freestanding memset
    uint8_t BufB[32]; // 32-byte copy verified via freestanding memcpy and memcmp

    memset(BufA, 0x5A, sizeof(BufA));

    memcpy(BufB, BufA, sizeof(BufB));

    UT_EQ(Stats, Logger, static_cast<uint64_t>(memcmp(BufA, BufB, sizeof(BufA))), 0ULL);
    BufB[17] = 0x5B;
    UT_CHECK(Stats, Logger, memcmp(BufA, BufB, sizeof(BufA)) < 0);
}

//---------------------------------
// Verifies freestanding strlen, strcmp, strncmp, strchr, and strtoul implementations
void TestStringAndNumberHelpers(UnitTestStats* Stats, ConsoleLogger* Logger)
{
    const char* Text = "ZeroCrt12345"; // Constant string literal parsed by strlen, strchr, and strtoul

    UT_EQ(Stats, Logger, strlen(Text), 12ULL);
    UT_EQ(Stats, Logger, static_cast<uint64_t>(strcmp("abc", "abc")), 0ULL);

    UT_CHECK(Stats, Logger, strcmp("abc", "abd") < 0);

    UT_EQ(Stats, Logger, static_cast<uint64_t>(strncmp("ZeroCrtA", "ZeroCrtB", 7)), 0ULL);

    const char* Found = strchr(Text, '1'); // Pointer to first digit substring located by strchr()

    UT_CHECK(Stats, Logger, Found != nullptr);

    char* EndPtr = nullptr; // Pointer receiving the first unparsed character from strtoul

    unsigned long Parsed = strtoul(Found, &EndPtr, 10); // Unsigned decimal integer parsed by strtoul()

    UT_EQ(Stats, Logger, Parsed, 12345ULL);

    UT_CHECK(Stats, Logger, EndPtr != nullptr && *EndPtr == '\0');
}

//---------------------------------
// Verifies atomic spinlock pthread_mutex_init, lock, and unlock stubs used by libsupc++
void TestPthreadMutexStubs(UnitTestStats* Stats, ConsoleLogger* Logger)
{
    uint32_t LockWord = 99U; // 32-bit spinlock word tested via pthread_mutex_init/lock/unlock

    UT_EQ(Stats, Logger, static_cast<uint64_t>(pthread_mutex_init(&LockWord, nullptr)), 0ULL);
    UT_EQ(Stats, Logger, LockWord, 0ULL);

    UT_EQ(Stats, Logger, static_cast<uint64_t>(pthread_mutex_lock(&LockWord)), 0ULL);
    UT_EQ(Stats, Logger, LockWord, 1ULL);

    UT_EQ(Stats, Logger, static_cast<uint64_t>(pthread_mutex_unlock(&LockWord)), 0ULL);
    UT_EQ(Stats, Logger, LockWord, 0ULL);
}
} // namespace

//---------------------------------
// Registers and executes all 6 guarded memory allocator and Zero-CRT stub unit tests
void RegisterAndRunMemoryAndCrtTests(UnitTestStats* Stats, ConsoleLogger* Logger)
{
    Logger->WriteText("[Suite 1: Memory Allocator & Zero-CRT Stubs]\r\n");

    RunUnitTestCase(Stats, Logger, "01. MallocAlignmentAndZeroSize", &TestMallocAlignmentAndZeroSize);
    RunUnitTestCase(Stats, Logger, "02. ReallocGrowAndShrink", &TestReallocGrowAndShrink);
    RunUnitTestCase(Stats, Logger, "03. GlobalNewAndDelete", &TestGlobalNewAndDelete);
    RunUnitTestCase(Stats, Logger, "04. MemoryPrimitives", &TestMemoryPrimitives);
    RunUnitTestCase(Stats, Logger, "05. StringAndNumberHelpers", &TestStringAndNumberHelpers);
    RunUnitTestCase(Stats, Logger, "06. PthreadMutexStubs", &TestPthreadMutexStubs);
}
