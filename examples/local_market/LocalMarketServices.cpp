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
// Architectural Layer: Isolated Payment (Group 1) & Warehouse (Group 2) Microservices
// Purpose: Executes hardware-isolated payment settlement and cold-chain restock dispatch over SharedRingChannel.

#include "LocalMarketWorkflow.hpp"

namespace
{
alignas(64) NumaCluster g_ChildCluster; // Top-level NUMA cluster orchestrator coordinating per-node worker pools

TaskContext g_ChildTask; // Worker TaskContext running the isolated Payment or Warehouse service loop

volatile uint64_t g_Group1SettledCents = 0; // Total settled payment revenue in cents verified inside isolated Group 1
volatile uint32_t g_Group2Dispatched   = 0; // Total cold-chain restock units dispatched inside isolated Group 2

//---------------------------------
// Isolated Child Process (Group 1): Hardware-isolated Payment & Accounting Ledger
void IsolatedPaymentEngineRoutine(void*)
{
    BillingInstruction Bill = {}; // Incoming billing instruction dequeued by isolated Payment Group 1

    uint64_t Settled = 0; // Running total of settled payment cents verified in Group 1

    while (LocalMarket::g_ToPaymentBridge.Receive(&Bill))
    {
        if (Bill.CloseShift)
        {
            break;
        }

        Settled += Bill.TotalCents;

        BillingReceipt Receipt = {Bill.OrderId, Bill.TotalCents, true}; // Approved payment receipt sent back to Shop Floor Group 0

        LocalMarket::g_FromPaymentBridge.Send(Receipt);
    }

    __atomic_store_n(&g_Group1SettledCents, Settled, __ATOMIC_RELEASE);

    LocalMarket::g_FromPaymentBridge.Close();
}

//---------------------------------
// Isolated Child Process (Group 2): Warehouse / Cold-Chain Restock Service
void IsolatedWarehouseRoutine(void*)
{
    RestockRequest Req = {}; // Incoming cold-chain restock request dequeued by Warehouse Group 2

    uint32_t Dispatched = 0; // Running total of restock units dispatched by Warehouse Group 2

    while (LocalMarket::g_ToWarehouseBridge.Receive(&Req))
    {
        if (Req.CloseShift)
        {
            break;
        }

        Dispatched += Req.ReplenishQty;

        RestockDelivery Delivery = {Req.Category, Req.ReplenishQty}; // Restock delivery confirmation sent back to Shop Floor Group 0

        LocalMarket::g_FromWarehouseBridge.Send(Delivery);
    }

    __atomic_store_n(&g_Group2Dispatched, Dispatched, __ATOMIC_RELEASE);

    LocalMarket::g_FromWarehouseBridge.Close();
}
} // namespace

namespace LocalMarket
{
//---------------------------------
// Boots the NumaCluster inside isolated Payment Group 1 and runs the settlement service
int RunPaymentGroup1(ConsoleLogger* Logger)
{
    if (!g_ToPaymentBridge.OpenOrCreate("MarketShop_ToPayment", false) ||
        !g_FromPaymentBridge.OpenOrCreate("MarketShop_FromPayment", false))
    {
        return 2;
    }

    TriangularDiscipline Policy; // Active scheduling discipline policy instance

    g_ChildCluster.Initialize(4, &Policy);
    g_ChildCluster.StartAllNodes(2, 1000, 200);

    g_ChildTask.Initialize(1, 0, 0, &IsolatedPaymentEngineRoutine, nullptr, 32 * 1024);

    g_ChildCluster.SubmitTaskToNode(&g_ChildTask);

    while (__atomic_load_n(&g_ChildTask.State, __ATOMIC_ACQUIRE) != TaskState::Finished)
    {
        OsAPI::SleepMilliseconds(1);
    }

    g_ChildCluster.StopAllNodes();

    g_ChildTask.Destroy();

    g_ToPaymentBridge.Destroy();

    g_FromPaymentBridge.Destroy();

    if (Logger != nullptr)
    {
        Logger->WriteText("  [Isolated Payment Group 1] Settled Ledger Total (cents) = ");
        Logger->WriteUInt64(g_Group1SettledCents);
        Logger->WriteText("\r\n");
    }

    return (g_Group1SettledCents == 10500ULL) ? 0 : 3;
}

//---------------------------------
// Boots the NumaCluster inside isolated Warehouse Group 2 and runs the restock service
int RunWarehouseGroup2(ConsoleLogger* Logger)
{
    if (!g_ToWarehouseBridge.OpenOrCreate("MarketShop_ToWarehouse", false) ||
        !g_FromWarehouseBridge.OpenOrCreate("MarketShop_FromWarehouse", false))
    {
        return 4;
    }

    TriangularDiscipline Policy; // Active scheduling discipline policy instance

    g_ChildCluster.Initialize(4, &Policy);
    g_ChildCluster.StartAllNodes(2, 1000, 200);

    g_ChildTask.Initialize(1, 0, 0, &IsolatedWarehouseRoutine, nullptr, 32 * 1024);

    g_ChildCluster.SubmitTaskToNode(&g_ChildTask);

    while (__atomic_load_n(&g_ChildTask.State, __ATOMIC_ACQUIRE) != TaskState::Finished)
    {
        OsAPI::SleepMilliseconds(1);
    }

    g_ChildCluster.StopAllNodes();

    g_ChildTask.Destroy();

    g_ToWarehouseBridge.Destroy();

    g_FromWarehouseBridge.Destroy();

    if (Logger != nullptr)
    {
        Logger->WriteText("  [Isolated Warehouse Group 2] Cold-Chain Units Dispatched = ");
        Logger->WriteUInt64(g_Group2Dispatched);
        Logger->WriteText("\r\n");
    }

    return (g_Group2Dispatched == 30U) ? 0 : 5;
}
} // namespace LocalMarket
