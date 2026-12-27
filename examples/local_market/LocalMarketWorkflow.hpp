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
// Architectural Layer: Multi-Group Local Market Shop Domain Models & IPC Declarations
// Purpose: Declares order, billing, warehouse restock, and SLA timeout payloads across 3 isolated process groups.

#ifndef LOCAL_MARKET_WORKFLOW_HPP
#define LOCAL_MARKET_WORKFLOW_HPP

#include "ConsoleLogger.hpp"
#include "ProcessGroup.hpp"
#include "SharedRingChannel.hpp"
#include "TaskChannel.hpp"

// Product inventory categories sold on the Local Market shop floor
enum class ItemCategory : uint32_t
{
    Bakery  = 1, // Fresh baked goods inventory category
    Produce = 2, // Fresh fruits and vegetables inventory category
    Dairy   = 3  // Refrigerated dairy products inventory category
};

// Customer order record emitted by POS cashiers on the shop floor
struct ShopOrder
{
    uint32_t     OrderId;        // Unique customer order identifier
    ItemCategory Category;       // Requested product inventory category (Bakery, Produce, Dairy)
    uint32_t     Quantity;       // Number of product units ordered
    uint64_t     UnitPriceCents; // Unit item price in cents
    bool         IsVipCustomer;  // True if order was placed by a VIP loyalty customer
};

// Payment settlement request sent from Shop Floor (Group 0) to Payment (Group 1)
struct BillingInstruction
{
    uint32_t OrderId;    // Order ID associated with this billing instruction
    uint64_t TotalCents; // Total order amount in cents to be settled by Payment Group 1
    bool     CloseShift; // True when signaling Payment Group 1 to shut down cleanly
};

// Payment settlement confirmation returned from Payment (Group 1) to Shop Floor
struct BillingReceipt
{
    uint32_t OrderId;      // Order ID confirmed by this payment receipt
    uint64_t SettledCents; // Settled payment amount in cents returned by Payment Group 1
    bool     Approved;     // True when payment settlement succeeded
};

// Cold-chain inventory replenishment request sent to Warehouse (Group 2)
struct RestockRequest
{
    ItemCategory Category;     // Product category requiring cold-chain restock
    uint32_t     ReplenishQty; // Number of replenishment units requested from Warehouse Group 2
    bool         CloseShift;   // True when signaling Warehouse Group 2 to shut down cleanly
};

// Restock delivery confirmation returned from Warehouse (Group 2) to Shop Floor
struct RestockDelivery
{
    ItemCategory Category;     // Product category replenished by Warehouse Group 2
    uint32_t     DeliveredQty; // Number of restock units delivered back to Shop Floor Group 0
};

// Order approval or out-of-stock rejection record routed to the shop audit channel
struct AuditEntry
{
    uint32_t OrderId;    // Order ID recorded in the shop audit log
    uint32_t StatusCode; // 1 = Reserved & Billed, 2 = Out of Stock Rejected
};

// Shift SLA expiration signal waking SettlementAndAuditMuxRoutine via ChannelSelect
struct SlaTimeoutToken
{
    uint32_t ReasonCode; // 1 = Shift SLA Expired
};


//---------------------------------
// Shared Cross-Process IPC Bridges, Shop Floor Channels, & Group Entry Points
namespace LocalMarket
{
constexpr uint32_t kTotalOrders       = 12;    // Total customer orders processed across both POS cashiers (12)
constexpr uint32_t kLowStockThreshold = 14;    // Shelf stock threshold (14) triggering an automatic warehouse restock
constexpr uint32_t kRestockBatchQty   = 10;    // Fixed batch size (10 units) requested per warehouse replenishment
constexpr uint32_t kShiftSlaUs        = 50000; // 50 ms SLA window

extern SharedRingChannel<BillingInstruction, 16>
    g_ToPaymentBridge; // Cross-process SharedRingChannel sending billing instructions to Payment Group 1
extern SharedRingChannel<BillingReceipt, 16>
    g_FromPaymentBridge; // Cross-process SharedRingChannel returning payment receipts to Shop Floor Group 0
extern SharedRingChannel<RestockRequest, 16>
    g_ToWarehouseBridge; // Cross-process SharedRingChannel sending restock requests to Warehouse Group 2
extern SharedRingChannel<RestockDelivery, 16>
    g_FromWarehouseBridge; // Cross-process SharedRingChannel returning restock deliveries to Shop Floor Group 0

extern TaskChannel<ShopOrder, 8> g_IncomingOrders; // Intra-process TaskChannel streaming POS customer orders to InventoryRouterRoutine

extern TaskChannel<AuditEntry, 8> g_AuditChannel; // Intra-process TaskChannel streaming order audit entries to SettlementAndAuditMuxRoutine

extern TaskChannel<SlaTimeoutToken, 4> g_SlaCancelChannel; // Intra-process TaskChannel delivering 50 ms shift SLA timeout tokens

extern TaskMutex g_ShopLedgerMutex; // Cooperative TaskMutex serializing shop-floor inventory and revenue updates

extern uint32_t g_StockByCategory[4]; // Current shelf inventory unit counts indexed by ItemCategory

extern bool g_RestockTriggered[4]; // Per-category flags preventing duplicate cold-chain restock requests

extern uint32_t g_ExpectedRestockBatches; // Number of warehouse restock batches expected before closing the shift
extern uint32_t g_ReceivedRestockUnits;   // Total replenishment units received back from isolated Warehouse Group 2
extern uint32_t g_ApprovedOrders;         // Count of customer orders approved and billed during the shift
extern uint32_t g_RejectedOrders;         // Count of out-of-stock customer orders rejected during the shift

extern uint64_t g_TotalRevenueCents; // Total settled shop revenue in cents reconciled from Payment Group 1

extern volatile uint32_t g_ShiftClosed; // Atomic completion flag allowing ShiftSlaWatchdogRoutine to exit early

void PosCashierRoutine(void* Arg);

void InventoryRouterRoutine(void* Arg);

void SettlementAndAuditMuxRoutine(void* Arg);

void ShiftSlaWatchdogRoutine(void* Arg);

int RunShopFloorGroup0(ConsoleLogger* Logger);

int RunPaymentGroup1(ConsoleLogger* Logger);

int RunWarehouseGroup2(ConsoleLogger* Logger);
} // namespace LocalMarket

#endif
