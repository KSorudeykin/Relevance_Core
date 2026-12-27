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
// Architectural Layer: Hardware Fault-Guard Verification Interfaces
// Purpose: Declares destructive stack overflow, heap overflow, and double-free trap tests.

#ifndef FAULT_TESTS_HPP
#define FAULT_TESTS_HPP

#include "ConsoleLogger.hpp"

// Provides destructive stack overflow, heap overflow, and double-free trap tests
class FaultTests
{
public:
    static void RunDoubleFreeTest(ConsoleLogger* Logger);

    static void RunStackOverflowTest(ConsoleLogger* Logger, NumaCluster* Cluster);

    static void RunHeapOverflowTest(ConsoleLogger* Logger, NumaCluster* Cluster);
};

#endif
