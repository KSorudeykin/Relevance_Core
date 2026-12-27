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
// Architectural Layer: GNU/Linux x86_64 Dynamic libibverbs Loader & Resource Cleanup
// Purpose: Loads libibverbs.so.1 via dlopen/dlsym at runtime and releases QP, MR, CQ, PD, and HCA contexts.

#ifdef __linux__

#include "GnuLinuxNetInternal.hpp"
#include <dlfcn.h>

namespace
{
RdmaAbi::VerbsFunctionTable g_Verbs = {}; // Dynamically loaded libibverbs function table for InfiniBand/RoCEv2 RDMA
}


namespace GnuLinuxNetInternal
{
//---------------------------------
// Returns the dynamically resolved libibverbs function pointer table
RdmaAbi::VerbsFunctionTable* GetVerbsTable()
{
    return &g_Verbs;
}

//---------------------------------
// Dynamically loads libibverbs.so.1 via dlopen/dlsym without compile-time library dependencies
bool EnsureVerbsLoaded()
{
    if (g_Verbs.Loaded)
    {
        return (g_Verbs.ibv_open_device != nullptr);
    }

    g_Verbs.Loaded    = true;
    g_Verbs.LibHandle = dlopen("libibverbs.so.1", RTLD_NOW | RTLD_LOCAL);

    if (g_Verbs.LibHandle == nullptr)
    {
        return false;
    }

    g_Verbs.ibv_get_device_list  = reinterpret_cast<RdmaAbi::FnGetDeviceList>(dlsym(g_Verbs.LibHandle, "ibv_get_device_list"));
    g_Verbs.ibv_free_device_list = reinterpret_cast<RdmaAbi::FnFreeDeviceList>(dlsym(g_Verbs.LibHandle, "ibv_free_device_list"));
    g_Verbs.ibv_open_device      = reinterpret_cast<RdmaAbi::FnOpenDevice>(dlsym(g_Verbs.LibHandle, "ibv_open_device"));
    g_Verbs.ibv_close_device     = reinterpret_cast<RdmaAbi::FnCloseDevice>(dlsym(g_Verbs.LibHandle, "ibv_close_device"));
    g_Verbs.ibv_query_port       = reinterpret_cast<RdmaAbi::FnQueryPort>(dlsym(g_Verbs.LibHandle, "ibv_query_port"));
    g_Verbs.ibv_query_gid        = reinterpret_cast<RdmaAbi::FnQueryGid>(dlsym(g_Verbs.LibHandle, "ibv_query_gid"));
    g_Verbs.ibv_alloc_pd         = reinterpret_cast<RdmaAbi::FnAllocPd>(dlsym(g_Verbs.LibHandle, "ibv_alloc_pd"));
    g_Verbs.ibv_dealloc_pd       = reinterpret_cast<RdmaAbi::FnDeallocPd>(dlsym(g_Verbs.LibHandle, "ibv_dealloc_pd"));
    g_Verbs.ibv_reg_mr           = reinterpret_cast<RdmaAbi::FnRegMr>(dlsym(g_Verbs.LibHandle, "ibv_reg_mr"));
    g_Verbs.ibv_dereg_mr         = reinterpret_cast<RdmaAbi::FnDeregMr>(dlsym(g_Verbs.LibHandle, "ibv_dereg_mr"));
    g_Verbs.ibv_create_cq        = reinterpret_cast<RdmaAbi::FnCreateCq>(dlsym(g_Verbs.LibHandle, "ibv_create_cq"));
    g_Verbs.ibv_destroy_cq       = reinterpret_cast<RdmaAbi::FnDestroyCq>(dlsym(g_Verbs.LibHandle, "ibv_destroy_cq"));
    g_Verbs.ibv_create_qp        = reinterpret_cast<RdmaAbi::FnCreateQp>(dlsym(g_Verbs.LibHandle, "ibv_create_qp"));
    g_Verbs.ibv_modify_qp        = reinterpret_cast<RdmaAbi::FnModifyQp>(dlsym(g_Verbs.LibHandle, "ibv_modify_qp"));
    g_Verbs.ibv_destroy_qp       = reinterpret_cast<RdmaAbi::FnDestroyQp>(dlsym(g_Verbs.LibHandle, "ibv_destroy_qp"));

    return (g_Verbs.ibv_get_device_list != nullptr && g_Verbs.ibv_open_device != nullptr && g_Verbs.ibv_create_qp != nullptr &&
            g_Verbs.ibv_modify_qp != nullptr);
}

//---------------------------------
// Destroys RDMA Queue Pairs, deregisters Memory Regions, and closes Completion Queues
void DestroyRdmaEndpoint(IoUringEndpointState* St)
{
    if (St == nullptr)
    {
        return;
    }

    if (St->Rdma.Qp != nullptr)
    {
        g_Verbs.ibv_destroy_qp(St->Rdma.Qp);
    }

    if (St->Rdma.SendMr != nullptr)
    {
        g_Verbs.ibv_dereg_mr(St->Rdma.SendMr);
    }

    if (St->Rdma.RecvMr != nullptr)
    {
        g_Verbs.ibv_dereg_mr(St->Rdma.RecvMr);
    }

    if (St->Rdma.SendCq != nullptr)
    {
        g_Verbs.ibv_destroy_cq(St->Rdma.SendCq);
    }

    if (St->Rdma.RecvCq != nullptr)
    {
        g_Verbs.ibv_destroy_cq(St->Rdma.RecvCq);
    }

    if (St->Rdma.Pd != nullptr)
    {
        g_Verbs.ibv_dealloc_pd(St->Rdma.Pd);
    }

    if (St->Rdma.Ctx != nullptr)
    {
        g_Verbs.ibv_close_device(St->Rdma.Ctx);
    }

    St->Rdma = {};
}
} // namespace GnuLinuxNetInternal

#endif
