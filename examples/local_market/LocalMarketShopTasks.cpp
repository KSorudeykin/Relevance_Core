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
// Architectural Layer: Shop Floor POS, Inventory Router, Audit Mux, & SLA Watchdog Tasks
// Purpose: Implements multi-stage branching, inventory reservation, and 50 ms SLA enforcement on the shop floor.

#include "LocalMarketWorkflow.hpp"

namespace LocalMarket
{
//---------------------------------
// Stage 1 (POS Cashiers): Emits customer orders
void PosCashierRoutine(void* Arg)
{
    uint32_t CashierId = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(Arg)); // 1-based POS cashier worker identifier

    for (uint32_t i = 0; i < (kTotalOrders / 2U); i++) // Grid column or primary loop iteration index
    {
        uint32_t OrderNum = ((CashierId - 1U) * (kTotalOrders / 2U)) + i + 1U; // Unique sequential order number assigned by POS cashier

        ItemCategory Cat = static_cast<ItemCategory>((OrderNum % 3U) + 1U); // Product ItemCategory enum selected for customer order

        ShopOrder Order = {}; // Customer ShopOrder record constructed and emitted by POS cashier

        Order.OrderId        = OrderNum;
        Order.Category       = Cat;
        Order.Quantity       = (OrderNum == 11U) ? 50U : 2U; // Order #11 triggers Out-of-Stock branch
        Order.UnitPriceCents = 250ULL * static_cast<uint64_t>(Cat);
        Order.IsVipCustomer  = ((OrderNum % 3U) == 0U);

        g_IncomingOrders.Send(Order);

        SchedulerEngine::Safepoint();
    }
}

//---------------------------------
// Stage 2 (Inventory Router): Reserves stock & branches to Payment IPC, Warehouse IPC, & Audit
void InventoryRouterRoutine(void*)
{
    for (uint32_t Processed = 0; Processed < kTotalOrders; Processed++) // Count of customer orders routed so far (0..kTotalOrders)
    {
        ShopOrder Order = {}; // Dequeued customer ShopOrder being reserved and dispatched

        if (!g_IncomingOrders.Receive(&Order))
        {
            break;
        }

        uint32_t CatIdx         = static_cast<uint32_t>(Order.Category); // Zero-based Cat element index
        bool     Reserved       = false;                                 // True if sufficient shelf stock was available to fulfill Order
        bool     TriggerRestock = false;                                 // True if remaining stock crossed below kLowStockThreshold

        g_ShopLedgerMutex.Lock();

        if (g_StockByCategory[CatIdx] >= Order.Quantity)
        {
            g_StockByCategory[CatIdx] -= Order.Quantity;
            Reserved                   = true;

            if (g_StockByCategory[CatIdx] < kLowStockThreshold && !g_RestockTriggered[CatIdx])
            {
                g_RestockTriggered[CatIdx] = true;
                g_ExpectedRestockBatches++;
                TriggerRestock = true;
            }
        }

        g_ShopLedgerMutex.Unlock();

        if (Reserved)
        {
            BillingInstruction Bill = {// BillingInstruction forwarded across IPC to isolated Payment Group 1
                                       Order.OrderId, static_cast<uint64_t>(Order.Quantity) * Order.UnitPriceCents, false};

            g_ToPaymentBridge.Send(Bill);

            if (TriggerRestock)
            {
                RestockRequest Req = {Order.Category, kRestockBatchQty,
                                      false}; // RestockRequest forwarded across IPC to isolated Warehouse Group 2

                g_ToWarehouseBridge.Send(Req);
            }

            AuditEntry Audit = {Order.OrderId, 1U}; // Approved order AuditEntry sent to SettlementAndAuditMuxRoutine

            g_AuditChannel.Send(Audit);
        }
        else
        {
            AuditEntry Audit = {Order.OrderId, 2U}; // Out-of-stock rejected AuditEntry sent to SettlementAndAuditMuxRoutine

            g_AuditChannel.Send(Audit);
        }
    }

    BillingInstruction EndBilling = {0U, 0ULL, true}; // Shutdown sentinel BillingInstruction closing Payment Group 1

    g_ToPaymentBridge.Send(EndBilling);

    RestockRequest EndWarehouse = {ItemCategory::Bakery, 0U, true}; // Shutdown sentinel RestockRequest closing Warehouse Group 2

    g_ToWarehouseBridge.Send(EndWarehouse);
}

//---------------------------------
// Stage 3A (Settlement, Restock, & Audit Multiplexer with SLA Timeout)
void SettlementAndAuditMuxRoutine(void*)
{
    IChannelSelectable* Watched[2] = {&g_SlaCancelChannel, &g_AuditChannel}; // Array of selectable channel pointers passed to WaitAny

    uint32_t AuditCount = 0; // Number of order audit records processed via ChannelSelect::WaitAny

    while (AuditCount < kTotalOrders)
    {
        int32_t Ready = ChannelSelect::WaitAny(Watched, 2); // 0-based index of the ready channel returned by ChannelSelect::WaitAny

        if (Ready == 0)
        {
            SlaTimeoutToken Sig = {}; // SLA timeout token dequeued when ShiftSlaWatchdogRoutine fires

            g_SlaCancelChannel.TryReceive(&Sig);
            break;
        }

        else if (Ready == 1)
        {
            AuditEntry Entry = {}; // AuditEntry dequeued from g_AuditChannel during multiplexer loop

            while (g_AuditChannel.TryReceive(&Entry))
            {
                g_ShopLedgerMutex.Lock();

                if (Entry.StatusCode == 1U)
                {
                    g_ApprovedOrders++;
                }
                else
                {
                    g_RejectedOrders++;
                }

                g_ShopLedgerMutex.Unlock();

                AuditCount++;
            }
        }
    }

    uint32_t ExpectedReceipts = 0; // Total approved orders awaiting payment receipts from Group 1
    uint32_t ExpectedRestocks = 0; // Total warehouse restock batches awaiting delivery notices from Group 2

    g_ShopLedgerMutex.Lock();
    ExpectedReceipts = g_ApprovedOrders;
    ExpectedRestocks = g_ExpectedRestockBatches;
    g_ShopLedgerMutex.Unlock();

    for (uint32_t r = 0; r < ExpectedReceipts; r++) // Cluster rank or receipt loop index
    {
        BillingReceipt Receipt = {}; // Payment receipt received from Payment Group 1 over SharedRingChannel

        if (g_FromPaymentBridge.Receive(&Receipt) && Receipt.Approved)
        {
            g_ShopLedgerMutex.Lock();
            g_TotalRevenueCents += Receipt.SettledCents;
            g_ShopLedgerMutex.Unlock();
        }
    }

    for (uint32_t w = 0; w < ExpectedRestocks; w++) // Worker task index
    {
        RestockDelivery Delivery = {}; // Restock delivery notice received from Warehouse Group 2 over IPC

        if (g_FromWarehouseBridge.Receive(&Delivery))
        {
            uint32_t CatIdx = static_cast<uint32_t>(Delivery.Category); // Zero-based Cat element index

            g_ShopLedgerMutex.Lock();
            g_StockByCategory[CatIdx] += Delivery.DeliveredQty;
            g_ReceivedRestockUnits    += Delivery.DeliveredQty;
            g_ShopLedgerMutex.Unlock();
        }
    }

    __atomic_store_n(&g_ShiftClosed, 1U, __ATOMIC_SEQ_CST);
}

//---------------------------------
// Stage 3B (SLA Watchdog): Enforces 50 ms shift SLA unless Settlement closes early
void ShiftSlaWatchdogRoutine(void*)
{
    WorkerControl* Worker = SchedulerEngine::GetCurrentWorkerFromTls(); // Active OS worker thread control block resolved from TLS

    uint32_t Slices = kShiftSlaUs / 1000U; // Number of 1 ms cooperative sleep slices in the 50 ms SLA window

    for (uint32_t ms = 0; ms < Slices; ms++) // Timeout or elapsed duration in milliseconds
    {
        if (__atomic_load_n(&g_ShiftClosed, __ATOMIC_ACQUIRE) != 0)
        {
            return;
        }

        if (Worker != nullptr && Worker->OwnerEngine != nullptr)
        {
            Worker->OwnerEngine->TaskSleepUs(1000);
        }
    }

    if (__atomic_load_n(&g_ShiftClosed, __ATOMIC_ACQUIRE) == 0)
    {
        SlaTimeoutToken Timeout = {1U}; // SlaTimeoutToken sent on g_SlaCancelChannel if shift exceeds SLA

        g_SlaCancelChannel.Send(Timeout);
    }
}
} // namespace LocalMarket
