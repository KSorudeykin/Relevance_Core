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
// Architectural Layer: Local Market Shop Floor (Group 0) Orchestrator
// Purpose: Opens shared-memory IPC bridges, spawns isolated child services, and verifies end-of-shift totals.

#include "LocalMarketWorkflow.hpp"

namespace LocalMarket
{
SharedRingChannel<BillingInstruction, 16>
    g_ToPaymentBridge; // Cross-process SharedRingChannel sending billing instructions to Payment Group 1
SharedRingChannel<BillingReceipt, 16>
    g_FromPaymentBridge; // Cross-process SharedRingChannel returning payment receipts to Shop Floor Group 0

SharedRingChannel<RestockRequest, 16> g_ToWarehouseBridge; // Cross-process SharedRingChannel sending restock requests to Warehouse Group 2

SharedRingChannel<RestockDelivery, 16>
    g_FromWarehouseBridge; // Cross-process SharedRingChannel returning restock deliveries to Shop Floor Group 0

alignas(64) TaskChannel<ShopOrder, 8> g_IncomingOrders; // Lock-free bounded Vyukov MPMC channel for cooperative task messaging

alignas(64) TaskChannel<AuditEntry, 8> g_AuditChannel; // Lock-free bounded Vyukov MPMC channel for cooperative task messaging

alignas(64) TaskChannel<SlaTimeoutToken, 4> g_SlaCancelChannel; // Lock-free bounded Vyukov MPMC channel for cooperative task messaging

alignas(64) TaskMutex g_ShopLedgerMutex; // Cooperative atomic CAS mutex parking contended tasks without OS blocking

uint32_t g_StockByCategory[4]     = {0, 20, 20, 15};              // Current shop-floor inventory levels indexed by ItemCategory
bool     g_RestockTriggered[4]    = {false, false, false, false}; // Per-category flags preventing duplicate warehouse restock requests
uint32_t g_ExpectedRestockBatches = 0;                            // Count of warehouse restock batches expected before closing the shift
uint32_t g_ReceivedRestockUnits   = 0;                            // Total restock units received back from isolated Warehouse Group 2
uint32_t g_ApprovedOrders         = 0;                            // Count of customer orders approved and billed during the shift
uint32_t g_RejectedOrders         = 0;                            // Count of out-of-stock customer orders rejected during the shift
uint64_t g_TotalRevenueCents      = 0;                            // Total settled shop revenue in cents reconciled from Payment Group 1
volatile uint32_t g_ShiftClosed   = 0;                            // Atomic completion flag allowing ShiftSlaWatchdogRoutine to exit early

} // namespace LocalMarket

namespace
{
alignas(64) NumaCluster g_ShopCluster; // Top-level NUMA cluster orchestrator coordinating per-node worker pools

alignas(64) ProcessGroupManager g_ShopGroups; // Supervisor managing hardware-isolated child process lifetimes

TaskContext g_ShopTasks[5]; // TaskContext blocks for POS cashiers, inventory router, audit mux, and SLA watchdog

} // namespace

namespace LocalMarket
{
//---------------------------------
// Orchestrates Shop Floor Group 0 tasks, spawns isolated Payment/Warehouse groups, and verifies totals
int RunShopFloorGroup0(ConsoleLogger* Logger)
{
    if (Logger != nullptr)
    {
        Logger->WriteText("=== LocalMarketWorkflow: Multi-Stage Branching + SLA + 3 Isolated Groups ===\r\n");
    }

    if (!g_ToPaymentBridge.OpenOrCreate("MarketShop_ToPayment", true) ||
        !g_FromPaymentBridge.OpenOrCreate("MarketShop_FromPayment", true) ||
        !g_ToWarehouseBridge.OpenOrCreate("MarketShop_ToWarehouse", true) ||
        !g_FromWarehouseBridge.OpenOrCreate("MarketShop_FromWarehouse", true))
    {
        return 1;
    }

    if (!g_ShopGroups.Initialize() || !g_ShopGroups.SpawnGroup(1, "MarketShop_Billing") ||
        !g_ShopGroups.SpawnGroup(2, "MarketShop_Warehouse"))
    {
        g_ShopGroups.Destroy();

        g_ToPaymentBridge.Destroy("MarketShop_ToPayment");

        g_FromPaymentBridge.Destroy("MarketShop_FromPayment");

        g_ToWarehouseBridge.Destroy("MarketShop_ToWarehouse");

        g_FromWarehouseBridge.Destroy("MarketShop_FromWarehouse");

        return 1;
    }

    TriangularDiscipline Policy; // Active scheduling discipline policy instance

    g_ShopCluster.Initialize(4, &Policy);
    g_ShopCluster.StartAllNodes(4, 1000, 200);

    g_IncomingOrders.Initialize();

    g_AuditChannel.Initialize();

    g_SlaCancelChannel.Initialize();

    g_ShopLedgerMutex.Initialize();

    g_ShopTasks[0].Initialize(10, 0, 0, &SettlementAndAuditMuxRoutine, nullptr, 32 * 1024);
    g_ShopTasks[1].Initialize(11, 0, 0, &ShiftSlaWatchdogRoutine, nullptr, 32 * 1024);
    g_ShopTasks[2].Initialize(20, 1, 0, &InventoryRouterRoutine, nullptr, 32 * 1024);
    g_ShopTasks[3].Initialize(30, 1, 0, &PosCashierRoutine, reinterpret_cast<void*>(1ULL), 32 * 1024);
    g_ShopTasks[4].Initialize(31, 1, 0, &PosCashierRoutine, reinterpret_cast<void*>(2ULL), 32 * 1024);

    for (uint32_t i = 0; i < 5; i++) // Grid column or primary loop iteration index
    {
        g_ShopCluster.SubmitTaskToNode(&g_ShopTasks[i]);
    }

    while (__atomic_load_n(&g_ShopTasks[0].State, __ATOMIC_ACQUIRE) != TaskState::Finished ||
           __atomic_load_n(&g_ShopTasks[1].State, __ATOMIC_ACQUIRE) != TaskState::Finished)
    {
        OsAPI::SleepMilliseconds(1);
    }

    g_ToPaymentBridge.Close();

    g_ToWarehouseBridge.Close();

    g_IncomingOrders.Close();

    g_AuditChannel.Close();

    g_SlaCancelChannel.Close();

    uint32_t ChildError   = 0; // First non-zero exit code returned by Payment or Warehouse child group
    uint32_t FailedGroups = g_ShopGroups.WaitAllGroups(&ChildError); // Count of isolated child process groups reporting non-zero exit

    g_ShopCluster.StopAllNodes();

    for (uint32_t i = 0; i < 5; i++) // Grid column or primary loop iteration index
    {
        g_ShopTasks[i].Destroy();
    }

    g_ShopGroups.Destroy();

    g_ToPaymentBridge.Destroy("MarketShop_ToPayment");

    g_FromPaymentBridge.Destroy("MarketShop_FromPayment");

    g_ToWarehouseBridge.Destroy("MarketShop_ToWarehouse");

    g_FromWarehouseBridge.Destroy("MarketShop_FromWarehouse");

    if (Logger != nullptr)
    {
        Logger->WriteText("Shop Summary -> Approved: ");
        Logger->WriteUInt64(g_ApprovedOrders);
        Logger->WriteText(" | Rejected: ");
        Logger->WriteUInt64(g_RejectedOrders);
        Logger->WriteText(" | Revenue (cents): ");
        Logger->WriteUInt64(g_TotalRevenueCents);
        Logger->WriteText(" | Cold-Chain Restocked Units: ");
        Logger->WriteUInt64(g_ReceivedRestockUnits);
        Logger->WriteText(" | Failed Groups: ");
        Logger->WriteUInt64(FailedGroups);
        Logger->WriteText("\r\n");
    }

    bool Passed = (FailedGroups == 0U && // True when child exit codes, order counts, revenue, and restocks match
                   g_ApprovedOrders == 11U && g_RejectedOrders == 1U && g_TotalRevenueCents == 10500ULL && g_ReceivedRestockUnits == 30U);

    return Passed ? 0 : ((ChildError != 0U) ? static_cast<int>(ChildError) : 1);
}
} // namespace LocalMarket
