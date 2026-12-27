// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Kirill Sorudeykin

//---------------------------------
// Architectural Layer: Shared-Memory IPC, ProcessGroup, Torus Mesh, & Binomial Reduce Unit Tests
// Purpose: Verifies SharedRingChannel wrap-around, ProcessGroupManager, CartesianTorusMesh, NetRingChannel, and BinomialTreeReduce.

#include "UnitTestHarness.hpp"
#include "ProcessGroup.hpp"
#include "SharedRingChannel.hpp"
#include "CartesianTorusMesh.hpp"
#include "BinomialTreeReduce.hpp"

namespace
{
// Per-rank configuration and output metrics for 2D Cartesian torus and tree-reduce tests
struct TorusRankArg
{
    uint32_t RankId;      // Zero-based distributed cluster rank identifier
    uint32_t RankCount;   // Total peer rank count in this torus/reduce test instance
    uint32_t Px;          // 2D Cartesian grid width (Px) for this torus test
    uint32_t Py;          // 2D Cartesian grid height (Py) for this torus test
    uint16_t BaseNsPort;  // Base TCP port for North/South torus connections
    uint16_t BaseEwPort;  // Base TCP port for East/West torus connections
    uint16_t BaseRedPort; // Base TCP port for BinomialTreeReduce connections
    uint64_t LocalVal;    // Input payload value contributed by this rank to BinomialTreeReduce
    uint64_t OutReduced;  // Final reduced sum received at Rank 0
    int      OutMeshRc;   // Return status from CartesianTorusMesh::Connect (0 = success)
    bool     OutRingOk;   // True when North/South NetRingChannel halo exchange succeeded
    bool     OutReduceOk; // True when BinomialTreeReduce::ReduceToRoot succeeded
};

//---------------------------------
// Executes Torus Peer Thread Proc routine
uint32_t TorusPeerThreadProc(void* RawArg)
{
    TorusRankArg* Arg = static_cast<TorusRankArg*>(RawArg); // Typed worker or thread argument structure pointer

    CartesianTorusConfig Cfg = {}; // Cartesian torus topology and port configuration for this peer thread

    Cfg.RankId             = Arg->RankId;
    Cfg.RankCount          = Arg->RankCount;
    Cfg.Px                 = Arg->Px;
    Cfg.Py                 = Arg->Py;
    Cfg.MaxPacketBytes     = sizeof(uint64_t);
    Cfg.TimeoutMs          = 3000U;
    Cfg.BaseNorthSouthPort = Arg->BaseNsPort;
    Cfg.BaseEastWestPort   = Arg->BaseEwPort;
    Cfg.NorthPeerIp        = "127.0.0.1";
    Cfg.EastPeerIp         = "127.0.0.1";

    CartesianTorusMesh Mesh; // 4-way N/S/E/W torus network mesh connecting distributed cluster ranks

    Arg->OutMeshRc = Mesh.Connect(Cfg);

    if (Arg->OutMeshRc != 0)
    {
        return 1;
    }

    if (Arg->Py > 1U)
    {
        NetRingChannel<uint64_t> NorthChan; // Zero-syscall network ring channel backed by RDMA, io_uring, or RIO
        NetRingChannel<uint64_t> SouthChan; // Zero-syscall network ring channel backed by RDMA, io_uring, or RIO

        NorthChan.AttachEndpoint(Mesh.GetNorthEndpoint());

        SouthChan.AttachEndpoint(Mesh.GetSouthEndpoint());

        uint64_t SendToken = 1000ULL + Arg->RankId; // Rank-tagged 64-bit token sent northward over NetRingChannel
        uint64_t RecvToken = 0;                     // 64-bit token received from the South neighbor over NetRingChannel

        NorthChan.PostSendAsync(SendToken);

        SouthChan.PostRecvAsync();

        bool SendOk = NorthChan.WaitSendComplete();           // True when asynchronous North halo send completes without error
        bool RecvOk = SouthChan.WaitRecvComplete(&RecvToken); // True when asynchronous South halo receive completes without error

        Arg->OutRingOk = (SendOk && RecvOk && RecvToken >= 1000ULL);
    }
    else
    {
        Arg->OutRingOk = true;
    }

    uint64_t Acc = Arg->LocalVal; // Loop accumulator preventing dead-code elimination

    Arg->OutReduceOk = BinomialTreeReduce::ReduceToRoot(Arg->RankId, Arg->RankCount, Arg->BaseRedPort, "127.0.0.1", 3000U, &Acc,
                                                        [](const uint64_t& A, const uint64_t& B) -> uint64_t { return A + B; });
    Arg->OutReduced  = Acc;

    Mesh.Destroy();

    return 0;
}
} // namespace

//---------------------------------
// Verifies SharedRingChannel FIFO ordering across ring wrap-around and Close() rejection
void TestSharedRingChannelWrapAndClose(UnitTestStats* Stats, ConsoleLogger* Logger)
{
    SharedRingChannel<uint64_t, 4> Ring; // Cross-process lock-free ring buffer mapped over OS shared memory

    UT_CHECK(Stats, Logger, Ring.OpenOrCreate("UnitTestSharedRing_0", true));

    uint64_t Out = 0; // Dequeued 64-bit value verified during SharedRingChannel wrap-around

    UT_CHECK(Stats, Logger, !Ring.TryReceive(&Out));

    for (uint64_t Step = 1; Step <= 10ULL; Step++) // Current simulation or iteration step index
    {
        UT_CHECK(Stats, Logger, Ring.TrySend(Step * 5ULL));
        UT_CHECK(Stats, Logger, Ring.TryReceive(&Out));

        UT_EQ(Stats, Logger, Out, Step * 5ULL);
    }

    Ring.Close();

    UT_CHECK(Stats, Logger, !Ring.TrySend(1ULL));

    Ring.Destroy("UnitTestSharedRing_0");
}


//---------------------------------
// Verifies ProcessGroupManager child spawning, --group= parsing, and clean exit collection
void TestProcessGroupManagerLifecycle(UnitTestStats* Stats, ConsoleLogger* Logger)
{
    UT_EQ(Stats, Logger, ProcessGroupManager::ParseCurrentGroupId(), 0ULL);

    ProcessGroupManager Mgr; // Supervisor managing hardware-isolated child process lifetimes

    UT_CHECK(Stats, Logger, Mgr.Initialize());
    UT_CHECK(Stats, Logger, Mgr.SpawnGroup(99, "UnitTestChildTag"));

    uint32_t FirstNonZero = 0;                                // First non-zero child exit code reported by WaitAllGroups
    uint32_t FailedCount  = Mgr.WaitAllGroups(&FirstNonZero); // Total count of Failed items

    Mgr.Destroy();

    UT_EQ(Stats, Logger, FailedCount, 0ULL);
    UT_EQ(Stats, Logger, FirstNonZero, 0ULL);
}


//---------------------------------
// Verifies 2D CartesianTorusMesh peer connection and async NetRingChannel halo transfer
void TestCartesianTorusAndNetRingChannel(UnitTestStats* Stats, ConsoleLogger* Logger)
{
    TorusRankArg Ranks[2] = {}; // Per-rank configuration and result blocks for 2-rank torus test

    Ranks[0] = {0, 2, 1, 2, 45100, 45200, 45300, 10ULL, 0, -1, false, false};
    Ranks[1] = {1, 2, 1, 2, 45100, 45200, 45300, 25ULL, 0, -1, false, false};

    OsAPI::OsHandle H0 =
        OsAPI::SpawnPinnedWorkerThread(&TorusPeerThreadProc, &Ranks[0], 0, 0); // Pinned OS thread handle for torus test Rank 0

    OsAPI::OsHandle H1 =
        OsAPI::SpawnPinnedWorkerThread(&TorusPeerThreadProc, &Ranks[1], 0, 1); // Pinned OS thread handle for torus test Rank 1

    UT_CHECK(Stats, Logger, H0 != nullptr);
    UT_CHECK(Stats, Logger, H1 != nullptr);

    OsAPI::JoinAndCloseThread(H0);
    OsAPI::JoinAndCloseThread(H1);

    UT_EQ(Stats, Logger, static_cast<uint64_t>(Ranks[0].OutMeshRc), 0ULL);
    UT_EQ(Stats, Logger, static_cast<uint64_t>(Ranks[1].OutMeshRc), 0ULL);

    UT_CHECK(Stats, Logger, Ranks[0].OutRingOk);
    UT_CHECK(Stats, Logger, Ranks[1].OutRingOk);
    UT_CHECK(Stats, Logger, Ranks[0].OutReduceOk);
    UT_CHECK(Stats, Logger, Ranks[1].OutReduceOk);

    UT_EQ(Stats, Logger, Ranks[0].OutReduced, 35ULL);
}


//---------------------------------
// Verifies asynchronous PostSendAsync/PostRecvAsync and completion polling over loopback TCP
void TestNetRingChannelAsyncRoundTrip(UnitTestStats* Stats, ConsoleLogger* Logger)
{
    OsAPI::NetSocket ListenSock = OsAPI::NetListenTcp(45410); // Non-blocking TCP listening socket descriptor/handle

    UT_CHECK(Stats, Logger, ListenSock != OsAPI::InvalidNetSocket);

    OsAPI::NetSocket ClientSock = OsAPI::NetConnectTcp("127.0.0.1", 45410, 2000); // Connected client-side non-blocking TCP socket handle
    OsAPI::NetSocket ServerSock = OsAPI::NetAcceptConnected(ListenSock, 2000);    // Accepted server-side non-blocking TCP socket handle

    OsAPI::NetCloseSocket(ListenSock);

    UT_CHECK(Stats, Logger, ClientSock != OsAPI::InvalidNetSocket);
    UT_CHECK(Stats, Logger, ServerSock != OsAPI::InvalidNetSocket);

    NetRingChannel<uint64_t> ClientChan; // Zero-syscall network ring channel backed by RDMA, io_uring, or RIO
    NetRingChannel<uint64_t> ServerChan; // Zero-syscall network ring channel backed by RDMA, io_uring, or RIO

    UT_CHECK(Stats, Logger, ClientChan.InitializeRing(ClientSock));
    UT_CHECK(Stats, Logger, ServerChan.InitializeRing(ServerSock));

    uint64_t SentVal = 0xCAFEBABE12345678ULL; // 64-bit sentinel pattern (0xCAFEBABE12345678) sent over loopback TCP
    uint64_t RecvVal = 0;                     // 64-bit pattern received by ServerChan verified against SentVal

    UT_CHECK(Stats, Logger, ServerChan.PostRecvAsync());
    UT_CHECK(Stats, Logger, ClientChan.PostSendAsync(SentVal));
    UT_CHECK(Stats, Logger, ClientChan.WaitSendComplete());
    UT_CHECK(Stats, Logger, ServerChan.WaitRecvComplete(&RecvVal));

    UT_EQ(Stats, Logger, RecvVal, SentVal);

    ClientChan.Close();

    ServerChan.Close();
}


//---------------------------------
// Verifies O(log2 N) BinomialTreeReduce aggregation across 4 concurrent peer ranks
void TestBinomialTreeReduceFourRanks(UnitTestStats* Stats, ConsoleLogger* Logger)
{
    TorusRankArg Ranks[4] = {}; // Per-rank configuration and result blocks for 4-rank tree-reduce test

    for (uint32_t r = 0; r < 4; r++) // Cluster rank or receipt loop index
    {
        Ranks[r] = {r, 4, 2, 2, 45500, 45600, 45700, static_cast<uint64_t>(r + 1U) * 10ULL, 0, -1, false, false};
    }

    OsAPI::OsHandle Handles[4] = {}; // Pinned OS worker thread handles for the 4 concurrent reduction ranks

    for (uint32_t r = 0; r < 4; r++) // Cluster rank or receipt loop index
    {
        Handles[r] = OsAPI::SpawnPinnedWorkerThread(&TorusPeerThreadProc, &Ranks[r], 0, r);
        UT_CHECK(Stats, Logger, Handles[r] != nullptr);
    }

    for (uint32_t r = 0; r < 4; r++) // Cluster rank or receipt loop index
    {
        OsAPI::JoinAndCloseThread(Handles[r]);

        UT_CHECK(Stats, Logger, Ranks[r].OutReduceOk);
    }

    UT_EQ(Stats, Logger, Ranks[0].OutReduced, 100ULL);
}


//---------------------------------
// Registers and executes all 5 shared-memory IPC, process-group, and cluster mesh unit tests
void RegisterAndRunIpcAndMeshTests(UnitTestStats* Stats, ConsoleLogger* Logger)
{
    Logger->WriteText("[Suite 5: Shared-Memory IPC, ProcessGroups, & Cluster Mesh]\r\n");

    RunUnitTestCase(Stats, Logger, "25. SharedRingChannelWrapAndClose", &TestSharedRingChannelWrapAndClose);
    RunUnitTestCase(Stats, Logger, "26. ProcessGroupManagerLifecycle", &TestProcessGroupManagerLifecycle);
    RunUnitTestCase(Stats, Logger, "27. CartesianTorusAndNetRingChannel", &TestCartesianTorusAndNetRingChannel);
    RunUnitTestCase(Stats, Logger, "28. NetRingChannelAsyncRoundTrip", &TestNetRingChannelAsyncRoundTrip);
    RunUnitTestCase(Stats, Logger, "29. BinomialTreeReduceFourRanks", &TestBinomialTreeReduceFourRanks);
}
