// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Kirill Sorudeykin
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://apache.org
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

//---------------------------------
// Architectural Layer: Windows x64 Winsock2 & Registered I/O (RIO) ABI Bindings
// Purpose: Declares ws2_32.dll prototypes and the RIO_EXTENSION_FUNCTION_TABLE structures used for zero-syscall registered network ring transfers.

#ifndef WIN32_NET_ABI_HPP
#define WIN32_NET_ABI_HPP

#include <stdint.h>

//---------------------------------
// Winsock2 (ws2_32.dll) & Registered I/O (RIO) constants, structures, & IAT bindings
namespace Win32Abi
{
constexpr uint32_t WsaeWouldBlock                 = 10035U;      // Winsock2 WSAEWOULDBLOCK (10035) non-blocking would-block error code
constexpr int32_t  AfInet                         = 2;           // AF_INET (2) IPv4 address family constant
constexpr int32_t  SockStream                     = 1;           // SOCK_STREAM (1) reliable byte-stream socket type
constexpr int32_t  IpProtoTcp                     = 6;           // IPPROTO_TCP (6) TCP transport protocol constant
constexpr int32_t  SolSocket                      = 0xFFFF;      // SOL_SOCKET (0xFFFF) socket-level option constant
constexpr int32_t  SoReuseAddr                    = 0x0004;      // SO_REUSEADDR (0x0004) socket address reuse option
constexpr int32_t  TcpNoDelay                     = 0x0001;      // TCP_NODELAY (0x0001) Nagle-disable socket option
constexpr uint32_t FionBio                        = 0x8004667EU; // FIONBIO (0x8004667E) ioctlsocket non-blocking mode command
constexpr uint32_t WsaFlagOverlapped              = 0x01U;       // WSA_FLAG_OVERLAPPED (0x01) overlapped I/O socket flag
constexpr uint32_t WsaFlagRegisteredIo            = 0x100U;      // WSA_FLAG_REGISTERED_IO (0x100) Winsock2 RIO socket flag
constexpr uint32_t SioGetMultipleExtensionFuncPtr = 0xC8000024U; // SIO_GET_MULTIPLE_EXTENSION_FUNCTION_POINTER WSAIoctl opcode

// 128-bit Globally Unique Identifier used for Winsock2 WSAIoctl extension queries
struct Guid
{
    uint32_t Data1;    // First 32-bit group of 128-bit GUID
    uint16_t Data2;    // Second 16-bit group of 128-bit GUID
    uint16_t Data3;    // Third 16-bit group of 128-bit GUID
    uint8_t  Data4[8]; // Final 8-byte array of 128-bit GUID
};

// WSAID_MULTIPLE_RIO = {8509e081-96dd-4005-b165-9e2ee8c79e3f}
constexpr Guid WsaIdMultipleRio = {// WSAID_MULTIPLE_RIO extension GUID queried via WSAIoctl
                                   0x8509E081U,
                                   0x96DDU,
                                   0x4005U,
                                   {0xB1, 0x65, 0x9E, 0x2E, 0xE8, 0xC7, 0x9E, 0x3F}};

typedef void* RioBufferId;
typedef void* RioCq;
typedef void* RioRq;

constexpr RioCq RioInvalidCq = nullptr; // RIO_INVALID_CQ null completion queue handle sentinel

constexpr RioRq RioInvalidRq = nullptr; // RIO_INVALID_RQ null request queue handle sentinel

constexpr uint32_t RioCorruptCq = 0xFFFFFFFFU; // RIO_CORRUPT_CQ (0xFFFFFFFF) error sentinel from RIODequeueCompletion

//---------------------------------
// Returns RIO_INVALID_BUFFERID ((RIO_BUFFERID)-1) for Registered I/O validation
inline RioBufferId RioInvalidBufferId()
{
    return reinterpret_cast<RioBufferId>(static_cast<uintptr_t>(-1));
}

// Winsock2 Registered I/O buffer slice descriptor (BufferId, Offset, Length)
struct RioBuf
{
    RioBufferId BufferId; // Registered RIO buffer handle returned by RIORegisterBuffer
    uint32_t    Offset;   // Byte offset within the registered RIO buffer slice
    uint32_t    Length;   // String or buffer byte length
};

// Winsock2 Registered I/O completion queue result entry
struct RioResult
{
    int32_t  Status;           // Operation return status or completion code
    uint32_t BytesTransferred; // Number of bytes transferred by the completed RIO operation
    uint64_t SocketContext;    // Caller-supplied 64-bit socket context passed to RIOCreateRequestQueue
    uint64_t RequestContext;   // Caller-supplied 64-bit request context passed to RIOSend/RIOReceive
};

typedef int32_t(__stdcall* FnRioReceive)(RioRq SocketQueue, const RioBuf* pData, uint32_t DataBufferCount, uint32_t Flags,
                                         void* RequestContext);
typedef int32_t(__stdcall* FnRioReceiveEx)(RioRq, const RioBuf*, uint32_t, const RioBuf*, const RioBuf*, const RioBuf*, const RioBuf*,
                                           uint32_t, void*);
typedef int32_t(__stdcall* FnRioSend)(RioRq SocketQueue, const RioBuf* pData, uint32_t DataBufferCount, uint32_t Flags,
                                      void* RequestContext);
typedef int32_t(__stdcall* FnRioSendEx)(RioRq, const RioBuf*, uint32_t, const RioBuf*, const RioBuf*, const RioBuf*, const RioBuf*,
                                        uint32_t, void*);
typedef void(__stdcall* FnRioCloseCompletionQueue)(RioCq Cq);
typedef RioCq(__stdcall* FnRioCreateCompletionQueue)(uint32_t QueueSize, void* NotificationCompletion);
typedef RioRq(__stdcall* FnRioCreateRequestQueue)(uintptr_t Socket, uint32_t MaxOutstandingReceive, uint32_t MaxReceiveDataBuffers,
                                                  uint32_t MaxOutstandingSend, uint32_t MaxSendDataBuffers, RioCq ReceiveCq, RioCq SendCq,
                                                  void* SocketContext);
typedef uint32_t(__stdcall* FnRioDequeueCompletion)(RioCq Cq, RioResult* Array, uint32_t ArraySize);
typedef void(__stdcall* FnRioDeregisterBuffer)(RioBufferId BufferId);
typedef int32_t(__stdcall* FnRioNotify)(RioCq Cq);
typedef RioBufferId(__stdcall* FnRioRegisterBuffer)(char* DataBuffer, uint32_t DataLength);
typedef int32_t(__stdcall* FnRioResizeCompletionQueue)(RioCq Cq, uint32_t QueueSize);
typedef int32_t(__stdcall* FnRioResizeRequestQueue)(RioRq Rq, uint32_t MaxOutstandingReceive, uint32_t MaxOutstandingSend);

// Dynamically loaded Winsock2 Registered I/O (RIO) function pointer table
struct RioExtensionFunctionTable
{
    uint32_t                   cbSize;                   // Byte size of RioExtensionFunctionTable populated by WSAIoctl
    FnRioReceive               RIOReceive;               // Resolved RIOReceive extension function pointer
    FnRioReceiveEx             RIOReceiveEx;             // Resolved RIOReceiveEx extension function pointer
    FnRioSend                  RIOSend;                  // Resolved RIOSend extension function pointer
    FnRioSendEx                RIOSendEx;                // Resolved RIOSendEx extension function pointer
    FnRioCloseCompletionQueue  RIOCloseCompletionQueue;  // Resolved RIOCloseCompletionQueue extension function pointer
    FnRioCreateCompletionQueue RIOCreateCompletionQueue; // Resolved RIOCreateCompletionQueue extension function pointer
    FnRioCreateRequestQueue    RIOCreateRequestQueue;    // Resolved RIOCreateRequestQueue extension function pointer
    FnRioDequeueCompletion     RIODequeueCompletion;     // Resolved RIODequeueCompletion extension function pointer
    FnRioDeregisterBuffer      RIODeregisterBuffer;      // Resolved RIODeregisterBuffer extension function pointer
    FnRioNotify                RIONotify;                // Resolved RIONotify extension function pointer
    FnRioRegisterBuffer        RIORegisterBuffer;        // Resolved RIORegisterBuffer extension function pointer
    FnRioResizeCompletionQueue RIOResizeCompletionQueue; // Resolved RIOResizeCompletionQueue extension function pointer
    FnRioResizeRequestQueue    RIOResizeRequestQueue;    // Resolved RIOResizeRequestQueue extension function pointer
};

// IPv4 socket address family, network-order port, and 32-bit IPv4 address
struct SockAddrIn
{
    int16_t  sin_family;  // Address family (AF_INET = 2) in IPv4 sockaddr_in
    uint16_t sin_port;    // 16-bit TCP port in network big-endian byte order
    uint32_t sin_addr;    // 32-bit IPv4 address in network big-endian byte order
    char     sin_zero[8]; // 8-byte zero padding matching standard 16-byte sockaddr_in
};

// Winsock2 WSAStartup initialization data block (408 bytes on x64)
struct WsaDataBlock
{
    uint8_t RawBytes[408]; // 408-byte opaque storage matching Win64 WSADATA layout
};

extern "C"
{
    __declspec(dllimport) int32_t __stdcall   WSAStartup(uint16_t VersionRequested, WsaDataBlock* WsaData);
    __declspec(dllimport) uintptr_t __stdcall socket(int32_t Af, int32_t Type, int32_t Protocol);
    __declspec(dllimport)                     uintptr_t __stdcall WSASocketW
    (
        int32_t Af,         // Address family specification (AF_INET)
        int32_t Type,       // Socket type specification (SOCK_STREAM)
        int32_t Protocol,   // Transport protocol identifier (IPPROTO_TCP)
        void* ProtocolInfo, // Optional WSAPROTOCOL_INFOW pointer (nullptr)
        uint32_t Group,     // Socket group ID (0 = no group)
        uint32_t Flags      // Socket attribute bitmask (OVERLAPPED | REGISTERED_IO)
    );
        __declspec(dllimport) int32_t __stdcall WSAIoctl
    (
        uintptr_t S,             // Target Winsock2 socket descriptor
        uint32_t IoControlCode,  // WSAIoctl control opcode (SIO_GET_MULTIPLE_EXTENSION_FUNCTION_POINTER)
        void* InBuffer,          // Pointer to input GUID buffer
        uint32_t InBufferSize,   // Byte size of input GUID buffer
        void* OutBuffer,         // Pointer to output extension function table
        uint32_t OutBufferSize,  // Byte size of output extension function table
        uint32_t* BytesReturned, // Output byte count populated by WSAIoctl
        void* Overlapped,        // Optional WSAOVERLAPPED structure pointer (nullptr)
        void* CompletionRoutine  // Optional completion callback pointer (nullptr)
    );

        __declspec(dllimport) int32_t __stdcall setsockopt(uintptr_t S, int32_t Level, int32_t OptName, const char* OptVal, int32_t OptLen);
    __declspec(dllimport) int32_t __stdcall     ioctlsocket(uintptr_t S, uint32_t Cmd, uint32_t* ArgP);
    __declspec(dllimport) int32_t __stdcall     bind(uintptr_t S, const SockAddrIn* Name, int32_t NameLen);
    __declspec(dllimport) int32_t __stdcall     listen(uintptr_t S, int32_t Backlog);
    __declspec(dllimport) uintptr_t __stdcall   accept(uintptr_t S, SockAddrIn* Addr, int32_t* AddrLen);
    __declspec(dllimport) int32_t __stdcall     connect(uintptr_t S, const SockAddrIn* Name, int32_t NameLen);
    __declspec(dllimport) int32_t __stdcall     send(uintptr_t S, const char* Buf, int32_t Len, int32_t Flags);
    __declspec(dllimport) int32_t __stdcall     recv(uintptr_t S, char* Buf, int32_t Len, int32_t Flags);
    __declspec(dllimport) int32_t __stdcall     closesocket(uintptr_t S);
    __declspec(dllimport) int32_t __stdcall     WSAGetLastError(void);
}
} // namespace Win32Abi

#endif
