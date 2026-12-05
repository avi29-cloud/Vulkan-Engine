// Headless validation of ParticleSystem on whatever Vulkan device is available.
#include "particles.hpp"
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <map>

static int g_valErrors = 0, g_valWarnings = 0;
static VKAPI_ATTR VkBool32 VKAPI_CALL dbg(VkDebugUtilsMessageSeverityFlagBitsEXT sev, VkDebugUtilsMessageTypeFlagsEXT,
                                          const VkDebugUtilsMessengerCallbackDataEXT* d, void*) {
    if (sev & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) { ++g_valErrors; std::cerr << "[VAL ERROR] " << d->pMessage << "\n"; }
    else if (sev & VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT) { ++g_valWarnings; std::cerr << "[VAL WARN] " << d->pMessage << "\n"; }
    return VK_FALSE;
}

struct Ctx { VkInstance inst; VkPhysicalDevice phys; VkDevice dev; VkQueue q; uint32_t qf; VkCommandPool pool; VkDebugUtilsMessengerEXT msg; };

static Ctx makeCtx(bool validate) {
    Ctx c{};
    VkApplicationInfo ai{VK_STRUCTURE_TYPE_APPLICATION_INFO}; ai.apiVersion = VK_API_VERSION_1_3;
    std::vector<const char*> layers, exts;
    if (validate) { layers.push_back("VK_LAYER_KHRONOS_validation"); exts.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME); exts.push_back(VK_EXT_VALIDATION_FEATURES_EXTENSION_NAME); }
    VkValidationFeatureEnableEXT en[] = {VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT, VK_VALIDATION_FEATURE_ENABLE_BEST_PRACTICES_EXT};
    VkValidationFeaturesEXT vf{VK_STRUCTURE_TYPE_VALIDATION_FEATURES_EXT}; vf.enabledValidationFeatureCount = 2; vf.pEnabledValidationFeatures = en;
    VkDebugUtilsMessengerCreateInfoEXT mi{VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};
    mi.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    mi.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT;
    mi.pfnUserCallback = dbg; vf.pNext = &mi;
    VkInstanceCreateInfo ii{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO}; ii.pApplicationInfo = &ai;
    ii.enabledLayerCount = layers.size(); ii.ppEnabledLayerNames = layers.data();
    ii.enabledExtensionCount = exts.size(); ii.ppEnabledExtensionNames = exts.data();
    if (validate) ii.pNext = &vf;
    if (vkCreateInstance(&ii, nullptr, &c.inst) != VK_SUCCESS) throw std::runtime_error("instance");
    if (validate) {
        auto f = (PFN_vkCreateDebugUtilsMessengerEXT)vkGetInstanceProcAddr(c.inst, "vkCreateDebugUtilsMessengerEXT");
        f(c.inst, &mi, nullptr, &c.msg);
    }
    uint32_t n = 0; vkEnumeratePhysicalDevices(c.inst, &n, nullptr);
    std::vector<VkPhysicalDevice> pd(n); vkEnumeratePhysicalDevices(c.inst, &n, pd.data());
    c.phys = pd[0];
    uint32_t qn = 0; vkGetPhysicalDeviceQueueFamilyProperties(c.phys, &qn, nullptr);
    std::vector<VkQueueFamilyProperties> qp(qn); vkGetPhysicalDeviceQueueFamilyProperties(c.phys, &qn, qp.data());
    for (uint32_t i = 0; i < qn; ++i) if ((qp[i].queueFlags & VK_QUEUE_COMPUTE_BIT) && (qp[i].queueFlags & VK_QUEUE_GRAPHICS_BIT)) { c.qf = i; break; }
    float pri = 1; VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO}; qi.queueFamilyIndex = c.qf; qi.queueCount = 1; qi.pQueuePriorities = &pri;
    VkPhysicalDeviceVulkan13Features f13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES}; f13.synchronization2 = VK_TRUE; f13.dynamicRendering = VK_TRUE;
    f13.shaderDemoteToHelperInvocation = VK_TRUE;
    VkDeviceCreateInfo di{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO}; di.pNext = &f13; di.queueCreateInfoCount = 1; di.pQueueCreateInfos = &qi;
    if (vkCreateDevice(c.phys, &di, nullptr, &c.dev) != VK_SUCCESS) throw std::runtime_error("device");
    vkGetDeviceQueue(c.dev, c.qf, 0, &c.q);
    VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO}; pi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT; pi.queueFamilyIndex = c.qf;
    vkCreateCommandPool(c.dev, &pi, nullptr, &c.pool);
    VkPhysicalDeviceProperties pr; vkGetPhysicalDeviceProperties(c.phys, &pr);
    std::cout << "Device: " << pr.deviceName << "  (API " << VK_API_VERSION_MAJOR(pr.apiVersion) << "." << VK_API_VERSION_MINOR(pr.apiVersion) << ")\n";
    return c;
}

// Run `frames` simulated frames the same way the renderer does: 2 frames in flight, one fence each.
static void runFrames(Ctx& c, ParticleSystem& ps, int frames) {
    const int F = 2;
    VkCommandBuffer cb[F]; VkFence fence[F];
    VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO}; ai.commandPool = c.pool; ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY; ai.commandBufferCount = F;
    vkAllocateCommandBuffers(c.dev, &ai, cb);
    VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO}; fi.flags = VK_FENCE_CREATE_SIGNALED_BIT;
    for (int i = 0; i < F; ++i) vkCreateFence(c.dev, &fi, nullptr, &fence[i]);
    for (int f = 0; f < frames; ++f) {
        int i = f % F;
        vkWaitForFences(c.dev, 1, &fence[i], VK_TRUE, UINT64_MAX);
        ps.collectTimings(i);
        vkResetFences(c.dev, 1, &fence[i]);
        vkResetCommandBuffer(cb[i], 0);
        VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO}; vkBeginCommandBuffer(cb[i], &bi);
        ps.recordCompute(cb[i], i);
        vkEndCommandBuffer(cb[i]);
        VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO}; si.commandBufferCount = 1; si.pCommandBuffers = &cb[i];
        vkQueueSubmit(c.q, 1, &si, fence[i]);
    }
    vkWaitForFences(c.dev, F, fence, VK_TRUE, UINT64_MAX);
    for (int i = 0; i < F; ++i) ps.collectTimings(i);
    for (int i = 0; i < F; ++i) vkDestroyFence(c.dev, fence[i], nullptr);
    vkFreeCommandBuffers(c.dev, c.pool, F, cb);
}

// Brute-force O(N^2) reference of ONE physics step (float32, same formulas as physics.comp).
static void cpuStep(const std::vector<float>& s, std::vector<float>& o, const ParticleSystem& ps) {
    const uint32_t N = ps.count; o.assign(s.size(), 0.f);
    const float diam = 2 * ps.radius, diam2 = diam * diam;
    for (uint32_t i = 0; i < N; ++i) {
        float p[3] = {s[i*8], s[i*8+1], s[i*8+2]}, v[3] = {s[i*8+4], s[i*8+5], s[i*8+6]};
        float F[3] = {0, 0, -ps.gravity};
        for (uint32_t j = 0; j < N; ++j) {
            if (j == i) continue;
            float d[3] = {p[0]-s[j*8], p[1]-s[j*8+1], p[2]-s[j*8+2]};
            float d2 = d[0]*d[0] + d[1]*d[1] + d[2]*d[2];
            if (d2 < diam2 && d2 > 1e-12f) {
                float dist = std::sqrt(d2), n[3] = {d[0]/dist, d[1]/dist, d[2]/dist};
                float rv = (v[0]-s[j*8+4])*n[0] + (v[1]-s[j*8+5])*n[1] + (v[2]-s[j*8+6])*n[2];
                float fn = std::max(ps.stiffness * (diam - dist) - ps.damping * rv, 0.f);
                for (int a = 0; a < 3; ++a) F[a] += fn * n[a];
            }
        }
        for (int a = 0; a < 3; ++a) v[a] += F[a] * ps.dt;
        float sp = std::sqrt(v[0]*v[0] + v[1]*v[1] + v[2]*v[2]);
        if (sp > 25.f) for (int a = 0; a < 3; ++a) v[a] *= 25.f / sp;
        for (int a = 0; a < 3; ++a) p[a] += v[a] * ps.dt;
        float lo = -ps.halfBox + ps.radius, hi = ps.halfBox - ps.radius;
        for (int a = 0; a < 3; ++a) {
            if (p[a] < lo) { p[a] = lo; if (v[a] < 0) v[a] = -v[a] * ps.restitution; }
            if (p[a] > hi) { p[a] = hi; if (v[a] > 0) v[a] = -v[a] * ps.restitution; }
        }
        for (int a = 0; a < 3; ++a) { o[i*8+a] = p[a]; o[i*8+4+a] = v[a]; }
    }
}

// Count distance tests: 27-cell grid search vs brute force.
static double gridTestsPerParticle(const std::vector<float>& s, const ParticleSystem& ps) {
    const uint32_t N = ps.count, n = ps.cellsPerAxis;
    std::vector<std::vector<uint32_t>> cell((size_t)n * n * n);
    auto cc = [&](float x) { return (int)std::clamp((int)std::floor((x + ps.halfBox) / ps.cellSize), 0, (int)n - 1); };
    for (uint32_t i = 0; i < N; ++i) cell[cc(s[i*8]) + n * (cc(s[i*8+1]) + n * (size_t)cc(s[i*8+2]))].push_back(i);
    double tot = 0;
    for (uint32_t i = 0; i < N; ++i) {
        int x = cc(s[i*8]), y = cc(s[i*8+1]), z = cc(s[i*8+2]);
        for (int dz = -1; dz <= 1; ++dz) for (int dy = -1; dy <= 1; ++dy) for (int dx = -1; dx <= 1; ++dx) {
            int a = x+dx, b = y+dy, c = z+dz;
            if (a < 0 || b < 0 || c < 0 || a >= (int)n || b >= (int)n || c >= (int)n) continue;
            tot += cell[a + n * (b + n * (size_t)c)].size() - ((a==x&&b==y&&c==z) ? 1 : 0);
        }
    }
    return tot / N;
}

int main(int argc, char** argv) {
    uint32_t N = argc > 1 ? std::atoi(argv[1]) : 8000;
    const std::string shaderDir = argc > 2 ? argv[2] : "build/shaders";
    const int settle = argc > 3 ? std::atoi(argv[3]) : 60;
    int fails = 0;
    auto expect = [&](bool ok, const char* what) { std::cout << (ok ? "  [PASS] " : "  [FAIL] ") << what << "\n"; if (!ok) ++fails; };
    {
        Ctx c = makeCtx(true);
        ParticleSystem ps;
        ps.initCompute(c.phys, c.dev, c.q, c.qf, c.pool, shaderDir, 2, N);
        std::cout << "N=" << ps.count << " radius=" << ps.radius << " cells/axis=" << ps.cellsPerAxis
                  << " padded=" << ps.padded << " blocks=" << ps.padded / 1024 << "\n";

        // graphics pipeline creation (no window needed) -- checks the draw-side objects are valid
        VkDescriptorSetLayoutBinding ub{0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr};
        VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO}; li.bindingCount = 1; li.pBindings = &ub;
        VkDescriptorSetLayout set0; vkCreateDescriptorSetLayout(c.dev, &li, nullptr, &set0);
        bool gfxOk = true; try { ps.initGraphics(set0, VK_FORMAT_B8G8R8A8_SRGB, VK_FORMAT_D32_SFLOAT, VK_FORMAT_UNDEFINED, VK_SAMPLE_COUNT_1_BIT); } catch (std::exception& e) { gfxOk = false; std::cerr << e.what() << "\n"; }

        std::cout << "\n[1] Pipeline + synchronization validation\n";
        std::vector<float> s0; ps.readback(s0);
        runFrames(c, ps, settle);                               // settle frames x 2 substeps
        expect(gfxOk, "particle graphics pipeline created");
        expect(g_valErrors == 0, "no validation / synchronization-validation errors during the run");

        std::cout << "\n[2] Correctness vs O(N^2) brute force (one step from a settled state)\n";
        std::vector<float> s1; ps.readback(s1);
        float maxMove = 0; for (size_t i = 0; i < s0.size(); ++i) maxMove = std::max(maxMove, std::fabs(s1[i]-s0[i]));
        expect(maxMove > 0.05f, "particles actually moved (simulation is running)");
        bool inBox = true, finite = true; float lo = -ps.halfBox + ps.radius - 1e-4f, hi = ps.halfBox - ps.radius + 1e-4f;
        for (uint32_t i = 0; i < ps.count; ++i) for (int a = 0; a < 3; ++a) { float x = s1[i*8+a]; if (!std::isfinite(x)) finite = false; if (x < lo || x > hi) inBox = false; }
        expect(finite, "all values finite"); expect(inBox, "all particles inside the box");
        { size_t contacts = 0; float dm = 2*ps.radius; for (uint32_t i = 0; i < ps.count; ++i) for (uint32_t j = i+1; j < ps.count; ++j) {
              float dx=s1[i*8]-s1[j*8], dy=s1[i*8+1]-s1[j*8+1], dz=s1[i*8+2]-s1[j*8+2]; if (dx*dx+dy*dy+dz*dz < dm*dm) ++contacts; }
          std::printf("  contacting pairs in this state: %zu (%.2f per particle)\n", contacts, 2.0*contacts/ps.count);
          expect(contacts > ps.count / 2, "state has many contacts (non-trivial comparison)"); }
        std::vector<float> ref; cpuStep(s1, ref, ps);
        ps.substeps = 1; runFrames(c, ps, 1);
        std::vector<float> s2; ps.readback(s2);
        double maxP = 0, maxV = 0, maxVabs = 0;
        for (uint32_t i = 0; i < ps.count; ++i) for (int a = 0; a < 3; ++a) {
            maxP = std::max(maxP, (double)std::fabs(s2[i*8+a] - ref[i*8+a]));
            maxV = std::max(maxV, (double)std::fabs(s2[i*8+4+a] - ref[i*8+4+a]));
            maxVabs = std::max(maxVabs, (double)std::fabs(ref[i*8+4+a]));
        }
        std::printf("  max |dpos| = %.3e   max |dvel| = %.3e   (max |vel| = %.3f)\n", maxP, maxV, maxVabs);
        expect(maxP < 1e-4 && maxV < 1e-2, "grid result matches brute force within float round-off");
        std::printf("  distance tests per particle: grid = %.1f, brute force = %u\n", gridTestsPerParticle(s1, ps), ps.count - 1);

        std::cout << "\n[3] Determinism (two identical runs, bitwise compare)\n";
        ps.substeps = 2;
        auto runOnce = [&](std::vector<float>& out) {
            ParticleSystem q; q.initCompute(c.phys, c.dev, c.q, c.qf, c.pool, shaderDir, 2, N);
            runFrames(c, q, 40); q.readback(out); q.destroy(); };
        std::vector<float> a, b; runOnce(a); runOnce(b);
        expect(a.size() == b.size() && std::memcmp(a.data(), b.data(), a.size() * 4) == 0, "bit-identical state after 80 steps");
        expect(g_valErrors == 0, "still no validation errors");

        ps.destroy();
        vkDestroyDescriptorSetLayout(c.dev, set0, nullptr);
        vkDestroyCommandPool(c.dev, c.pool, nullptr); vkDestroyDevice(c.dev, nullptr);
        auto d = (PFN_vkDestroyDebugUtilsMessengerEXT)vkGetInstanceProcAddr(c.inst, "vkDestroyDebugUtilsMessengerEXT"); d(c.inst, c.msg, nullptr);
        vkDestroyInstance(c.inst, nullptr);
    }
    std::cout << "\nvalidation errors: " << g_valErrors << ", warnings: " << g_valWarnings << "\n";
    std::cout << (fails == 0 ? "ALL TESTS PASSED\n" : "SOME TESTS FAILED\n");
    return fails;
}
