// StereoForge game-depth add-on for ReShade (StereoForgeDepth.addon64).
//
// Every frame, after ReShade's effects have run, it copies the texture that
// StereoForgeDepth.fx filled with the game's linear depth into a shared
// texture that StereoForge made for it (see Request / Target below).
//
// It also keeps the HUD flat: it saves a copy of the picture just before the
// game starts drawing its HUD and menus onto the screen (the moment the second
// draw lands on the back buffer: the first is the finished 3D scene), and one
// of the finished picture. StereoForgeDepth.fx marks where they differ as HUD.
//
// Direct3D 11, 12 and Vulkan games (the HUD snapshot: Direct3D only). Needs
// ReShade "with full add-on support".
#include <windows.h>
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <cstdio>
#include <mutex>
#include <unordered_map>
#include <atomic>
#define VK_NO_PROTOTYPES
#define VK_USE_PLATFORM_WIN32_KHR
#include <vulkan/vulkan.h>
#include <reshade.hpp>

using namespace reshade::api;

extern "C" { __declspec(dllexport) extern const char* NAME; __declspec(dllexport) extern const char* DESCRIPTION; }
const char* NAME = "StereoForge game depth";
const char* DESCRIPTION =
    "Shares the game's depth buffer with StereoForge for exact 3D (needs StereoForgeDepth.fx enabled).";

namespace sfdepth
{
    // ReShade is built with Visual C++, which returns any struct from a member
    // function through a hidden pointer passed after `this`. GCC may return
    // small ones in a register instead, so these calls go through the vtable
    // by hand, the Visual C++ way. (The vtable layouts themselves match: the
    // interfaces have no overloaded virtuals and no virtual destructors.)
    template <class C, class F> size_t Slot(F C::*pmf)
    {
        struct { ptrdiff_t ptr, adj; } raw;
        static_assert(sizeof(pmf) == sizeof(raw), "unexpected member pointer size");
        memcpy(&raw, &pmf, sizeof(raw));
        return size_t(raw.ptr - 1) / sizeof(void*);   // GCC: virtual = 1 + vtable byte offset
    }
    template <class R, class... A> R CallRet(const void* obj, size_t slot, A... args)
    {
        using Fn = R* (*)(const void*, R*, A...);
        void* const* vt = *static_cast<void* const* const*>(obj);
        R r{};
        reinterpret_cast<Fn>(vt[slot])(obj, &r, args...);
        return r;
    }

    effect_technique FindTechnique(effect_runtime* rt, const char* fx, const char* name)
    { return CallRet<effect_technique>(rt, Slot(&effect_runtime::find_technique), fx, name); }
    effect_texture_variable FindTexture(effect_runtime* rt, const char* fx, const char* name)
    { return CallRet<effect_texture_variable>(rt, Slot(&effect_runtime::find_texture_variable), fx, name); }
    resource ResourceFromView(device* dev, resource_view v)
    { return CallRet<resource>(dev, Slot(&device::get_resource_from_view), v.handle); }
    resource BackBuffer(effect_runtime* sc, uint32_t index)
    { return CallRet<resource>(sc, Slot(&effect_runtime::get_back_buffer), index); }
    effect_uniform_variable FindUniform(effect_runtime* rt, const char* fx, const char* name)
    { return CallRet<effect_uniform_variable>(rt, Slot(&effect_runtime::find_uniform_variable), fx, name); }
    resource_desc ResourceDesc(device* dev, resource res)
    { return CallRet<resource_desc>(dev, Slot(&device::get_resource_desc), res.handle); }

    // Kept in step with StereoForge's gamedepth.h. StereoForge makes the shared
    // texture (Direct3D 12 opens Direct3D 11's shared textures reliably; the
    // other way round, Direct3D 11 refuses Direct3D 12's), so:
    //   add-on -> "Local\StereoForgeGameDepth": the size needed, and a frame count
    //   StereoForge -> "Local\StereoForgeDepthTarget": a texture of that size
    struct Request
    {
        uint32_t magic;        // 'SFGD'
        uint32_t version;      // 2
        uint32_t pid;          // the game's process
        uint32_t width, height;
        uint32_t api;          // 11 or 12
        uint64_t hwnd;         // the game window ReShade draws to
        volatile uint32_t frame;   // goes up every frame the depth is copied
        uint32_t reserved;
    };
    struct Target
    {
        uint32_t magic;        // 'SFTX'
        uint32_t version;      // 2
        uint32_t pid;          // StereoForge's process (the handle lives there)
        uint32_t width, height;
        uint32_t generation;   // goes up when StereoForge makes a new texture
        uint64_t handle;       // NT handle of a shared R32_FLOAT texture
    };
    const uint32_t kRequestMagic = 0x44474653, kTargetMagic = 0x58544653;

    HANDLE g_map = nullptr;
    Request* g_req = nullptr;
    HANDLE g_targetMap = nullptr;
    const Target* g_target = nullptr;
    unsigned g_targetRetry = 0;

    device* g_dev = nullptr;
    command_queue* g_queue = nullptr;
    resource g_shared = { 0 };
    uint32_t g_w = 0, g_h = 0, g_generation = 0, g_failedGeneration = ~0u;

    bool OpenRequest()
    {
        if (g_req) return true;
        g_map = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(Request), L"Local\\StereoForgeGameDepth");
        if (!g_map) return false;
        g_req = static_cast<Request*>(MapViewOfFile(g_map, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Request)));
        return g_req != nullptr;
    }

    bool OpenTarget()
    {
        if (g_target) return true;
        if (g_targetRetry++ % 60) return false;   // StereoForge not running: look again in a second or so
        g_targetMap = OpenFileMappingW(FILE_MAP_READ, FALSE, L"Local\\StereoForgeDepthTarget");
        if (!g_targetMap) return false;
        g_target = static_cast<const Target*>(MapViewOfFile(g_targetMap, FILE_MAP_READ, 0, 0, sizeof(Target)));
        if (!g_target) { CloseHandle(g_targetMap); g_targetMap = nullptr; }
        return g_target != nullptr;
    }

    namespace vkshare { void Release(); }

    void Release()
    {
        vkshare::Release();
        if (g_dev && g_shared.handle)
        {
            if (g_queue) g_queue->wait_idle();
            g_dev->destroy_resource(g_shared);
        }
        g_shared = { 0 };
        g_dev = nullptr;
        g_queue = nullptr;
        g_w = g_h = 0;
        g_generation = 0;
    }

    // Opens StereoForge's texture in the game's device.
    bool OpenShared(effect_runtime* runtime, device* dev, const Target& t)
    {
        HANDLE sf = OpenProcess(PROCESS_DUP_HANDLE, FALSE, t.pid);
        if (!sf) return false;
        HANDLE mine = nullptr;
        const BOOL dup = DuplicateHandle(sf, reinterpret_cast<HANDLE>(t.handle), GetCurrentProcess(), &mine, 0, FALSE, DUPLICATE_SAME_ACCESS);
        CloseHandle(sf);
        if (!dup) return false;
        const resource_desc desc(t.width, t.height, 1, 1, format::r32_float, 1, memory_heap::default_,
                                 resource_usage::copy_dest | resource_usage::shader_resource | resource_usage::render_target,
                                 resource_flags::shared | resource_flags::shared_nt_handle);
        HANDLE h = mine;
        const bool ok = dev->create_resource(desc, nullptr, resource_usage::general, &g_shared, &h);
        CloseHandle(mine);
        if (!ok) { g_shared = { 0 }; return false; }
        g_dev = dev;
        g_queue = runtime->get_command_queue();
        g_w = t.width;
        g_h = t.height;
        g_generation = t.generation;
        return true;
    }


    // ----- HUD detection ------------------------------------------------------
    namespace hud
    {
        effect_runtime* g_rt = nullptr;
        device* g_hdev = nullptr;
        resource g_pre = { 0 }, g_post = { 0 };
        resource_view g_preSrv = { 0 }, g_postSrv = { 0 };
        uint32_t g_w = 0, g_h = 0;
        format g_fmt = format::unknown;
        uint64_t g_bb[8] = {};
        uint32_t g_bbCount = 0;
        std::mutex g_mu;
        std::unordered_map<command_list*, uint64_t> g_bound;   // command list -> back buffer it draws to (0 = other)
        std::atomic<int> g_draws{ 0 };
        std::atomic<bool> g_snapped{ false };
        bool g_bind = true;

        void Release()
        {
            if (g_hdev)
            {
                if (g_rt && g_rt->get_command_queue()) g_rt->get_command_queue()->wait_idle();
                if (g_preSrv.handle) g_hdev->destroy_resource_view(g_preSrv);
                if (g_postSrv.handle) g_hdev->destroy_resource_view(g_postSrv);
                if (g_pre.handle) g_hdev->destroy_resource(g_pre);
                if (g_post.handle) g_hdev->destroy_resource(g_post);
            }
            g_pre = g_post = { 0 };
            g_preSrv = g_postSrv = { 0 };
            g_w = g_h = 0;
            g_fmt = format::unknown;
            g_bind = true;
        }

        bool IsBackBuffer(uint64_t h)
        {
            for (uint32_t i = 0; i < g_bbCount; ++i) if (g_bb[i] == h) return true;
            return false;
        }

        // Called at the start of ReShade's effects: back buffers known, copies the size.
        bool Ensure(effect_runtime* rt, resource bb)
        {
            device* dev = rt->get_device();
            g_rt = rt;
            g_bbCount = std::min<uint32_t>(rt->get_back_buffer_count(), 8);
            for (uint32_t i = 0; i < g_bbCount; ++i) g_bb[i] = BackBuffer(rt, i).handle;
            const resource_desc bd = ResourceDesc(dev, bb);
            if (g_pre.handle && g_hdev == dev && g_w == bd.texture.width && g_h == bd.texture.height && g_fmt == bd.texture.format)
                return true;
            Release();
            g_hdev = dev;
            const resource_desc desc(bd.texture.width, bd.texture.height, 1, 1, bd.texture.format, 1, memory_heap::default_,
                                     resource_usage::copy_dest | resource_usage::shader_resource);
            if (!dev->create_resource(desc, nullptr, resource_usage::shader_resource, &g_pre) ||
                !dev->create_resource(desc, nullptr, resource_usage::shader_resource, &g_post))
            {
                Release();
                return false;
            }
            const resource_view_desc vd(format_to_default_typed(bd.texture.format, 0));
            if (!dev->create_resource_view(g_pre, resource_usage::shader_resource, vd, &g_preSrv) ||
                !dev->create_resource_view(g_post, resource_usage::shader_resource, vd, &g_postSrv))
            {
                Release();
                return false;
            }
            g_w = bd.texture.width;
            g_h = bd.texture.height;
            g_fmt = bd.texture.format;
            g_bind = true;
            return true;
        }

        void Snapshot(command_list* cmd, resource bb, resource dst)
        {
            const resource both[2] = { bb, dst };
            const resource_usage before[2] = { resource_usage::render_target, resource_usage::shader_resource };
            const resource_usage during[2] = { resource_usage::copy_source, resource_usage::copy_dest };
            cmd->barrier(2, both, before, during);
            cmd->copy_resource(bb, dst);
            cmd->barrier(2, both, during, before);
        }

        void OnBind(command_list* cmd, uint32_t count, const resource_view* rtvs, resource_view)
        {
            if (!g_pre.handle || !g_hdev) return;
            uint64_t bb = 0;
            if (count > 0 && rtvs && rtvs[0].handle)
            {
                const resource r = ResourceFromView(g_hdev, rtvs[0]);
                if (IsBackBuffer(r.handle)) bb = r.handle;
            }
            std::lock_guard<std::mutex> lk(g_mu);
            if (bb) g_bound[cmd] = bb;
            else g_bound.erase(cmd);
        }

        // Second draw onto the back buffer this frame: the first finished the 3D
        // scene, this one starts the HUD. Copy the picture first.
        bool OnDraw(command_list* cmd)
        {
            if (!g_pre.handle || g_snapped.load()) return false;
            uint64_t bb;
            {
                std::lock_guard<std::mutex> lk(g_mu);
                auto it = g_bound.find(cmd);
                if (it == g_bound.end()) return false;
                bb = it->second;
            }
            if (g_draws.fetch_add(1) + 1 == 2)
            {
                Snapshot(cmd, resource{ bb }, g_pre);
                g_snapped = true;
            }
            return false;
        }
        bool OnDrawPlain(command_list* cmd, uint32_t, uint32_t, uint32_t, uint32_t) { return OnDraw(cmd); }
        bool OnDrawIndexed(command_list* cmd, uint32_t, uint32_t, uint32_t, int32_t, uint32_t) { return OnDraw(cmd); }
        bool OnDrawIndirect(command_list* cmd, indirect_command type, resource, uint64_t, uint32_t, uint32_t)
        { return type == indirect_command::dispatch ? false : OnDraw(cmd); }

        void OnBeginEffects(effect_runtime* rt, command_list* cmd, resource_view rtv, resource_view)
        {
            device* dev = rt->get_device();
            if (dev->get_api() != device_api::d3d11 && dev->get_api() != device_api::d3d12) return;
            const resource bb = BackBuffer(rt, rt->get_current_back_buffer_index());
            if (!bb.handle || !Ensure(rt, bb)) return;
            Snapshot(cmd, bb, g_post);   // the finished picture, HUD included, before any effect
            if (g_bind)
            {
                rt->update_texture_bindings("SF_PREUI", g_preSrv, g_preSrv);
                rt->update_texture_bindings("SF_POSTUI", g_postSrv, g_postSrv);
                g_bind = false;
            }
            const effect_uniform_variable have = FindUniform(rt, "StereoForgeDepth.fx", "SF_HavePreUI");
            if (have.handle)
            {
                const bool v = g_snapped.load();
                rt->set_uniform_value_bool(have, &v, 1, 0);
            }
        }

        void EndFrame()
        {
            g_draws = 0;
            g_snapped = false;
        }

        void OnReloaded(effect_runtime*) { g_bind = true; }
    }


    // ----- Vulkan ------------------------------------------------------------
    // ReShade's own shared textures in Vulkan use a kind of handle Direct3D 11
    // can't open, so here the add-on talks to Vulkan itself: it imports
    // StereoForge's Direct3D 11 texture as a Vulkan image and copies into it.
    namespace vkshare
    {
        PFN_vkGetDeviceProcAddr gdpa = nullptr;
        PFN_vkCreateImage CreateImage = nullptr;
        PFN_vkDestroyImage DestroyImage = nullptr;
        PFN_vkGetImageMemoryRequirements GetImageMemoryRequirements = nullptr;
        PFN_vkAllocateMemory AllocateMemory = nullptr;
        PFN_vkFreeMemory FreeMemory = nullptr;
        PFN_vkBindImageMemory BindImageMemory = nullptr;
        PFN_vkGetMemoryWin32HandlePropertiesKHR GetHandleProps = nullptr;
        PFN_vkCmdPipelineBarrier CmdPipelineBarrier = nullptr;
        PFN_vkCmdCopyImage CmdCopyImage = nullptr;
        PFN_vkDeviceWaitIdle DeviceWaitIdle = nullptr;

        VkDevice g_vdev = VK_NULL_HANDLE;
        VkImage g_img = VK_NULL_HANDLE;
        VkDeviceMemory g_mem = VK_NULL_HANDLE;
        bool g_fresh = true;   // layout still undefined
        bool g_logged = false;

        void Log(const char* m) { reshade::log::message(reshade::log::level::warning, m); }

        bool Load(VkDevice d)
        {
            if (g_vdev == d && CmdCopyImage) return true;
            if (!gdpa)
            {
                HMODULE vk = GetModuleHandleW(L"vulkan-1.dll");
                if (!vk) return false;
                gdpa = reinterpret_cast<PFN_vkGetDeviceProcAddr>(reinterpret_cast<void*>(GetProcAddress(vk, "vkGetDeviceProcAddr")));
                if (!gdpa) return false;
            }
            auto get = [&](const char* n) { return gdpa(d, n); };
            CreateImage = (PFN_vkCreateImage)get("vkCreateImage");
            DestroyImage = (PFN_vkDestroyImage)get("vkDestroyImage");
            GetImageMemoryRequirements = (PFN_vkGetImageMemoryRequirements)get("vkGetImageMemoryRequirements");
            AllocateMemory = (PFN_vkAllocateMemory)get("vkAllocateMemory");
            FreeMemory = (PFN_vkFreeMemory)get("vkFreeMemory");
            BindImageMemory = (PFN_vkBindImageMemory)get("vkBindImageMemory");
            GetHandleProps = (PFN_vkGetMemoryWin32HandlePropertiesKHR)get("vkGetMemoryWin32HandlePropertiesKHR");
            CmdPipelineBarrier = (PFN_vkCmdPipelineBarrier)get("vkCmdPipelineBarrier");
            CmdCopyImage = (PFN_vkCmdCopyImage)get("vkCmdCopyImage");
            DeviceWaitIdle = (PFN_vkDeviceWaitIdle)get("vkDeviceWaitIdle");
            g_vdev = d;
            return CreateImage && DestroyImage && GetImageMemoryRequirements && AllocateMemory && FreeMemory &&
                   BindImageMemory && CmdPipelineBarrier && CmdCopyImage && DeviceWaitIdle;
        }

        void Release()
        {
            if (g_vdev && (g_img || g_mem) && DeviceWaitIdle) DeviceWaitIdle(g_vdev);
            if (g_img) DestroyImage(g_vdev, g_img, nullptr);
            if (g_mem) FreeMemory(g_vdev, g_mem, nullptr);
            g_img = VK_NULL_HANDLE;
            g_mem = VK_NULL_HANDLE;
            g_fresh = true;
        }

        // `handle`: StereoForge's texture, already duplicated into this process.
        bool Open(VkDevice d, HANDLE handle, uint32_t w, uint32_t h)
        {
            Release();
            if (!Load(d)) { Log("StereoForge: Vulkan functions not found."); return false; }

            VkExternalMemoryImageCreateInfo ext{ VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO };
            ext.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D11_TEXTURE_BIT;
            VkImageCreateInfo ci{ VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
            ci.pNext = &ext;
            ci.imageType = VK_IMAGE_TYPE_2D;
            ci.format = VK_FORMAT_R32_SFLOAT;
            ci.extent = { w, h, 1 };
            ci.mipLevels = 1;
            ci.arrayLayers = 1;
            ci.samples = VK_SAMPLE_COUNT_1_BIT;
            ci.tiling = VK_IMAGE_TILING_OPTIMAL;
            ci.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
            ci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
            ci.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            if (CreateImage(d, &ci, nullptr, &g_img) != VK_SUCCESS) { g_img = VK_NULL_HANDLE; Log("StereoForge: vkCreateImage failed."); return false; }

            VkMemoryRequirements req{};
            GetImageMemoryRequirements(d, g_img, &req);
            uint32_t bits = req.memoryTypeBits;
            if (GetHandleProps)
            {
                VkMemoryWin32HandlePropertiesKHR hp{ VK_STRUCTURE_TYPE_MEMORY_WIN32_HANDLE_PROPERTIES_KHR };
                if (GetHandleProps(d, VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D11_TEXTURE_BIT, handle, &hp) == VK_SUCCESS && (bits & hp.memoryTypeBits))
                    bits &= hp.memoryTypeBits;
            }
            uint32_t type = 0;
            while (type < 32 && !(bits & (1u << type))) ++type;
            if (type >= 32) { Release(); Log("StereoForge: no Vulkan memory type for the shared texture."); return false; }

            VkMemoryDedicatedAllocateInfo ded{ VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO };
            ded.image = g_img;
            VkImportMemoryWin32HandleInfoKHR imp{ VK_STRUCTURE_TYPE_IMPORT_MEMORY_WIN32_HANDLE_INFO_KHR };
            imp.pNext = &ded;
            imp.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D11_TEXTURE_BIT;
            imp.handle = handle;
            VkMemoryAllocateInfo ai{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
            ai.pNext = &imp;
            ai.allocationSize = req.size;
            ai.memoryTypeIndex = type;
            const VkResult r = AllocateMemory(d, &ai, nullptr, &g_mem);
            if (r != VK_SUCCESS)
            {
                g_mem = VK_NULL_HANDLE;
                char m[160];
                snprintf(m, sizeof(m), "StereoForge: importing StereoForge's texture into Vulkan failed (%d). Is VK_KHR_external_memory_win32 available?", (int)r);
                Log(m);
                Release();
                return false;
            }
            if (BindImageMemory(d, g_img, g_mem, 0) != VK_SUCCESS) { Release(); Log("StereoForge: vkBindImageMemory failed."); return false; }
            g_fresh = true;
            return true;
        }

        void Copy(command_list* cmd, resource src, uint32_t w, uint32_t h)
        {
            VkCommandBuffer cb = (VkCommandBuffer)cmd->get_native();
            const resource_usage before = resource_usage::shader_resource, during = resource_usage::copy_source;
            cmd->barrier(1, &src, &before, &during);   // the effect texture is ReShade's: let ReShade move it

            VkImageMemoryBarrier b{ VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
            b.srcAccessMask = g_fresh ? 0 : VK_ACCESS_MEMORY_READ_BIT;
            b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            b.oldLayout = g_fresh ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_GENERAL;
            b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            b.image = g_img;
            b.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
            CmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);

            VkImageCopy region{};
            region.srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
            region.dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
            region.extent = { w, h, 1 };
            CmdCopyImage(cb, (VkImage)src.handle, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, g_img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);

            b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT;
            b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            b.newLayout = VK_IMAGE_LAYOUT_GENERAL;
            CmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
            g_fresh = false;

            cmd->barrier(1, &src, &during, &before);
        }
    }

    void OnFinishEffectsInner(effect_runtime* runtime, command_list* cmd);
    void OnFinishEffects(effect_runtime* runtime, command_list* cmd, resource_view, resource_view)
    {
        OnFinishEffectsInner(runtime, cmd);
        hud::EndFrame();   // ready for the next frame's HUD snapshot
    }

    void OnFinishEffectsInner(effect_runtime* runtime, command_list* cmd)
    {
        device* dev = runtime->get_device();
        const device_api api = dev->get_api();
        if (api != device_api::d3d11 && api != device_api::d3d12 && api != device_api::vulkan) return;
        const bool vulkan = api == device_api::vulkan;

        const effect_technique tech = FindTechnique(runtime, "StereoForgeDepth.fx", "StereoForgeDepth");
        if (!tech.handle || !runtime->get_technique_state(tech)) return;   // effect off: StereoForge uses AI depth
        const effect_texture_variable var = FindTexture(runtime, "StereoForgeDepth.fx", "StereoForgeDepthTex");
        if (!var.handle) return;
        resource_view srv = { 0 };
        runtime->get_texture_binding(var, &srv, nullptr);
        if (!srv.handle) return;
        const resource src = ResourceFromView(dev, srv);
        if (!src.handle) return;
        const resource_desc sd = ResourceDesc(dev, src);
        if (sd.texture.format != format::r32_float) return;
        if (!OpenRequest()) return;

        // Ask StereoForge for a texture this size.
        g_req->version = 2;
        g_req->pid = GetCurrentProcessId();
        g_req->width = sd.texture.width;
        g_req->height = sd.texture.height;
        g_req->api = vulkan ? 1 : api == device_api::d3d12 ? 12 : 11;   // 1 = Vulkan
        g_req->hwnd = reinterpret_cast<uint64_t>(runtime->get_hwnd());
        MemoryBarrier();
        g_req->magic = kRequestMagic;

        if (!OpenTarget()) return;
        const Target t = *g_target;
        const bool usable = t.magic == kTargetMagic && t.version == 2 && t.handle &&
                            t.width == sd.texture.width && t.height == sd.texture.height;
        if (!usable) { if (g_shared.handle || vkshare::g_img) Release(); return; }

        if (vulkan)
        {
            const VkDevice vd = (VkDevice)dev->get_native();
            if (!vkshare::g_img || vkshare::g_vdev != vd || g_generation != t.generation)
            {
                Release();
                if (t.generation == g_failedGeneration) return;
                bool ok = false;
                if (HANDLE sf = OpenProcess(PROCESS_DUP_HANDLE, FALSE, t.pid))
                {
                    HANDLE mine = nullptr;
                    if (DuplicateHandle(sf, reinterpret_cast<HANDLE>(t.handle), GetCurrentProcess(), &mine, 0, FALSE, DUPLICATE_SAME_ACCESS))
                    {
                        ok = vkshare::Open(vd, mine, t.width, t.height);
                        CloseHandle(mine);
                    }
                    CloseHandle(sf);
                }
                if (!ok) { g_failedGeneration = t.generation; return; }
                g_dev = dev;
                g_generation = t.generation;
                reshade::log::message(reshade::log::level::info, "StereoForge: sharing the game's depth (Vulkan).");
            }
            vkshare::Copy(cmd, src, t.width, t.height);
            g_req->frame = g_req->frame + 1;
            return;
        }

        if (!g_shared.handle || g_dev != dev || g_generation != t.generation)
        {
            Release();
            if (t.generation == g_failedGeneration) return;   // already tried this one
            if (!OpenShared(runtime, dev, t))
            {
                g_failedGeneration = t.generation;
                char msg[160];
                snprintf(msg, sizeof(msg), "StereoForge: couldn't open StereoForge's depth texture (error %lu).", GetLastError());
                reshade::log::message(reshade::log::level::error, msg);
                return;
            }
            reshade::log::message(reshade::log::level::info, "StereoForge: sharing the game's depth.");
        }

        const resource both[2] = { src, g_shared };
        const resource_usage before[2] = { resource_usage::shader_resource, resource_usage::general };
        const resource_usage during[2] = { resource_usage::copy_source, resource_usage::copy_dest };
        cmd->barrier(2, both, before, during);
        cmd->copy_resource(src, g_shared);
        cmd->barrier(2, both, during, before);
        g_req->frame = g_req->frame + 1;
    }

    void OnDestroyRuntime(effect_runtime* runtime)
    {
        if (runtime == hud::g_rt) { hud::Release(); hud::g_rt = nullptr; hud::g_hdev = nullptr; }
        if (runtime->get_device() == g_dev) Release();
    }
}

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID)
{
    switch (reason)
    {
    case DLL_PROCESS_ATTACH:
        if (!reshade::register_addon(module)) return FALSE;
        reshade::register_event<reshade::addon_event::reshade_finish_effects>(sfdepth::OnFinishEffects);
        reshade::register_event<reshade::addon_event::destroy_effect_runtime>(sfdepth::OnDestroyRuntime);
        reshade::register_event<reshade::addon_event::reshade_begin_effects>(sfdepth::hud::OnBeginEffects);
        reshade::register_event<reshade::addon_event::reshade_reloaded_effects>(sfdepth::hud::OnReloaded);
        reshade::register_event<reshade::addon_event::bind_render_targets_and_depth_stencil>(sfdepth::hud::OnBind);
        reshade::register_event<reshade::addon_event::draw>(sfdepth::hud::OnDrawPlain);
        reshade::register_event<reshade::addon_event::draw_indexed>(sfdepth::hud::OnDrawIndexed);
        reshade::register_event<reshade::addon_event::draw_or_dispatch_indirect>(sfdepth::hud::OnDrawIndirect);
        break;
    case DLL_PROCESS_DETACH:
        if (sfdepth::g_req) { sfdepth::g_req->magic = 0; UnmapViewOfFile(sfdepth::g_req); }
        if (sfdepth::g_map) CloseHandle(sfdepth::g_map);
        if (sfdepth::g_target) UnmapViewOfFile(sfdepth::g_target);
        if (sfdepth::g_targetMap) CloseHandle(sfdepth::g_targetMap);
        reshade::unregister_addon(module);
        break;
    }
    return TRUE;
}
