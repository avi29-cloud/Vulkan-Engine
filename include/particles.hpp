// particles.hpp -- GPU particle system for the VulkanEngine project.
//
//  * Particle state lives in two device-local SSBOs (A and B) that are used
//    in "ping-pong" fashion: a frame reads one and writes the other.
//  * A bounded uniform grid (linearised 3D -> 1D spatial hash) is rebuilt on
//    the GPU every sub-step with a counting sort: clear -> count -> prefix sum
//    -> scatter -> per-cell sort.
//  * Every dependency between two dispatches is an explicit sync2 memory
//    barrier (shader write -> shader read/write).
//  * The particle SSBO is drawn directly (instanced billboards), so after the
//    one-time upload nothing is copied between CPU and GPU.
//
// Only <vulkan/vulkan.h> is needed (Vulkan 1.3: synchronization2).
#pragma once
#include <vulkan/vulkan.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

class ParticleSystem {
public:
    // ---- run-time tunables ("core physics parameters") ----------------------
    float stiffness   = 20000.0f;   // contact spring k
    float damping     = 40.0f;      // contact damper c
    float gravity     = 9.81f;      // acts along -z
    float restitution = 0.4f;       // wall bounce
    float dt          = 1.0f / 240.0f;
    int   substeps    = 2;          // simulation steps per rendered frame
    bool  paused      = false;

    // ---- derived configuration (valid after initCompute) --------------------
    uint32_t count        = 0;
    float    radius       = 0.0f;
    float    halfBox      = 2.0f;
    uint32_t cellsPerAxis = 0;
    uint32_t padded       = 0;      // cells^3 rounded up to a multiple of 1024
    float    cellSize     = 0.0f;
    double   avgComputeMs = 0.0;    // smoothed GPU time of the whole sim stage

    // =========================================================================
    void initCompute(VkPhysicalDevice phys, VkDevice dev, VkQueue queue, uint32_t queueFamily,
                     VkCommandPool pool, const std::string& shaderDir,
                     uint32_t framesInFlight, uint32_t particleCount)
    {
        phys_ = phys; dev_ = dev; queue_ = queue; qFamily_ = queueFamily; pool_ = pool;
        shaderDir_ = shaderDir; frames_ = framesInFlight;
        count = std::max<uint32_t>(particleCount, 1u);

        // Particle radius so that the particles fill ~30% of the domain volume.
        const double V = std::pow(2.0 * halfBox, 3.0);
        radius = (float)std::cbrt(0.30 * V / (count * 4.18879));
        // Grid: cell edge >= 2r (so neighbours are in the 27 surrounding cells) and
        // at most 101 cells per axis (101^3 <= 2^20, which keeps the scan to 2 levels).
        cellsPerAxis = (uint32_t)std::clamp(std::floor(2.0 * halfBox / (2.0 * radius)), 1.0, 101.0);
        cellSize     = 2.0f * halfBox / (float)cellsPerAxis;
        uint64_t cells3 = (uint64_t)cellsPerAxis * cellsPerAxis * cellsPerAxis;
        padded = (uint32_t)((cells3 + 1023u) / 1024u * 1024u);
        numBlocks_ = padded / 1024u;

        vkGetPhysicalDeviceMemoryProperties(phys_, &memProps_);
        createBuffers();
        createComputeObjects();
        uploadInitialState();
        createTimestamps();
    }

    void initGraphics(VkDescriptorSetLayout set0, VkFormat color, VkFormat depth, VkFormat stencil,
                      VkSampleCountFlagBits msaa)
    {
        // set 1: one storage buffer (the particles) read by the vertex shader
        VkDescriptorSetLayoutBinding b{};
        b.binding = 0; b.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        b.descriptorCount = 1; b.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
        VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        li.bindingCount = 1; li.pBindings = &b;
        check(vkCreateDescriptorSetLayout(dev_, &li, nullptr, &gfxSetLayout_), "gfx set layout");

        VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2};
        VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        pi.maxSets = 2; pi.poolSizeCount = 1; pi.pPoolSizes = &ps;
        check(vkCreateDescriptorPool(dev_, &pi, nullptr, &gfxPool_), "gfx pool");
        VkDescriptorSetLayout ls[2] = {gfxSetLayout_, gfxSetLayout_};
        VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ai.descriptorPool = gfxPool_; ai.descriptorSetCount = 2; ai.pSetLayouts = ls;
        check(vkAllocateDescriptorSets(dev_, &ai, gfxSets_), "gfx sets");
        for (int p = 0; p < 2; ++p) {
            VkDescriptorBufferInfo bi{partBuf_[p], 0, VK_WHOLE_SIZE};
            VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            w.dstSet = gfxSets_[p]; w.dstBinding = 0; w.descriptorCount = 1;
            w.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER; w.pBufferInfo = &bi;
            vkUpdateDescriptorSets(dev_, 1, &w, 0, nullptr);
        }

        VkDescriptorSetLayout both[2] = {set0, gfxSetLayout_};
        VkPushConstantRange pcr{VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(float)};
        VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pl.setLayoutCount = 2; pl.pSetLayouts = both;
        pl.pushConstantRangeCount = 1; pl.pPushConstantRanges = &pcr;
        check(vkCreatePipelineLayout(dev_, &pl, nullptr, &gfxLayout_), "gfx pipeline layout");

        VkShaderModule vs = loadModule("particle_vert.spv"), fs = loadModule("particle_frag.spv");
        VkPipelineShaderStageCreateInfo st[2]{};
        st[0].sType = st[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        st[0].stage = VK_SHADER_STAGE_VERTEX_BIT;   st[0].module = vs; st[0].pName = "main";
        st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT; st[1].module = fs; st[1].pName = "main";

        VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
        ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        vp.viewportCount = 1; vp.scissorCount = 1;
        VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        rs.polygonMode = VK_POLYGON_MODE_FILL; rs.cullMode = VK_CULL_MODE_NONE;
        rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE; rs.lineWidth = 1.0f;
        VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
        ms.rasterizationSamples = msaa;
        VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
        ds.depthTestEnable = VK_TRUE; ds.depthWriteEnable = VK_TRUE; ds.depthCompareOp = VK_COMPARE_OP_LESS;
        VkPipelineColorBlendAttachmentState ba{};
        ba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                            VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
        VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        cb.attachmentCount = 1; cb.pAttachments = &ba;
        VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo dy{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
        dy.dynamicStateCount = 2; dy.pDynamicStates = dyn;

        VkPipelineRenderingCreateInfo ri{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
        ri.colorAttachmentCount = 1; ri.pColorAttachmentFormats = &color;
        ri.depthAttachmentFormat = depth; ri.stencilAttachmentFormat = stencil;

        VkGraphicsPipelineCreateInfo gp{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        gp.pNext = &ri; gp.stageCount = 2; gp.pStages = st;
        gp.pVertexInputState = &vi; gp.pInputAssemblyState = &ia; gp.pViewportState = &vp;
        gp.pRasterizationState = &rs; gp.pMultisampleState = &ms; gp.pDepthStencilState = &ds;
        gp.pColorBlendState = &cb; gp.pDynamicState = &dy; gp.layout = gfxLayout_;
        gp.renderPass = VK_NULL_HANDLE; gp.basePipelineIndex = -1;
        check(vkCreateGraphicsPipelines(dev_, VK_NULL_HANDLE, 1, &gp, nullptr, &gfxPipeline_), "particle pipeline");
        vkDestroyShaderModule(dev_, vs, nullptr);
        vkDestroyShaderModule(dev_, fs, nullptr);
        hasGraphics_ = true;
    }

    // =========================================================================
    // Records the whole simulation stage (all sub-steps) into `cmd`.
    // Call OUTSIDE a rendering scope, before the draw that uses the particles.
    void recordCompute(VkCommandBuffer cmd, uint32_t frame)
    {
        frameTimed_[frame % frames_] = false;
        if (paused) return;
        const uint32_t q0 = (frame % frames_) * 2;
        if (haveTimestamps_) vkCmdResetQueryPool(cmd, queryPool_, q0, 2);

        // Previous frame's vertex reads / compute writes must finish before we write again.
        barrier(cmd, VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
        if (haveTimestamps_) vkCmdWriteTimestamp2(cmd, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, queryPool_, q0);

        for (int s = 0; s < substeps; ++s) {
            // descriptor set `parity_`: binding0 = buffer[parity] (read), binding1 = buffer[1-parity] (write)
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, computeLayout_, 0, 1,
                                    &computeSets_[parity_], 0, nullptr);
            const uint32_t gN = (count + 127u) / 128u, gC = (padded + 255u) / 256u, gS = (padded + 127u) / 128u;

            push(cmd, 0);
            run(cmd, kClear,    gC);
            run(cmd, kCount,    gN);
            run(cmd, kScan,     numBlocks_);               // per-block exclusive scan + block sums
            push(cmd, 1);
            run(cmd, kScan,     1);                        // scan the block sums (<= 1024 of them)
            push(cmd, 0);
            run(cmd, kAddSums,  gC);
            run(cmd, kScatter,  gN);
            run(cmd, kSortCells, gS);
            run(cmd, kPhysics,  gN);                       // reads buffer[parity], writes buffer[1-parity]
            parity_ ^= 1u;                                 // ping-pong swap (done on the host, no data moved)
        }
        // Make the final particle state visible to the vertex shader that draws it.
        barrier(cmd, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                VK_ACCESS_2_SHADER_STORAGE_READ_BIT);
        if (haveTimestamps_) vkCmdWriteTimestamp2(cmd, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, queryPool_, q0 + 1);
        frameTimed_[frame % frames_] = haveTimestamps_;
    }

    // Draw all particles as instanced billboards. `set0` is the application's
    // existing descriptor set (binding 0 = camera UBO).
    void recordDraw(VkCommandBuffer cmd, VkDescriptorSet set0)
    {
        if (!hasGraphics_) return;
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gfxPipeline_);
        VkDescriptorSet sets[2] = {set0, gfxSets_[parity_]};   // buffer[parity_] holds the newest state
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gfxLayout_, 0, 2, sets, 0, nullptr);
        vkCmdPushConstants(cmd, gfxLayout_, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(float), &radius);
        vkCmdDraw(cmd, 6, count, 0, 0);
    }

    // Call after the fence of `frame` has been waited on.
    void collectTimings(uint32_t frame)
    {
        const uint32_t f = frame % frames_;
        if (!frameTimed_[f]) return;
        uint64_t r[2] = {0, 0};
        if (vkGetQueryPoolResults(dev_, queryPool_, f * 2, 2, sizeof(r), r, sizeof(uint64_t),
                                  VK_QUERY_RESULT_64_BIT) != VK_SUCCESS) return;
        if (validBits_ < 64) { uint64_t m = (1ull << validBits_) - 1; r[0] &= m; r[1] &= m; }
        const double ms = double(r[1] - r[0]) * tsPeriodNs_ * 1e-6;
        lastComputeMs = ms;
        avgComputeMs = (avgComputeMs == 0.0) ? ms : avgComputeMs * 0.9 + ms * 0.1;
        frameTimed_[f] = false;
    }
    double lastComputeMs = 0.0;

    // Keyboard hook: pass the GLFW key code (letters equal their upper-case ASCII value).
    void onKey(int key)
    {
        switch (key) {
            case 'P': paused = !paused; break;
            case 'Q': stiffness *= 1.25f; break;
            case 'A': stiffness = std::max(500.0f, stiffness / 1.25f); break;
            case 'W': damping *= 1.25f; break;
            case 'S': damping = std::max(0.0f, damping / 1.25f); break;
            case 'E': gravity += 1.0f; break;
            case 'D': gravity -= 1.0f; break;
            default: break;
        }
    }

    std::string status() const
    {
        char b[256];
        std::snprintf(b, sizeof b, "%u particles | sim %.2f ms | k=%.0f c=%.0f g=%.1f%s",
                      count, avgComputeMs, stiffness, damping, gravity, paused ? " | PAUSED" : "");
        return b;
    }

    // Copy the newest state back to the CPU: 8 floats per particle (pos.xyz,0, vel.xyz,0).
    // Intended for testing/validation only -- never used in the frame loop.
    void readback(std::vector<float>& out)
    {
        const VkDeviceSize bytes = (VkDeviceSize)count * 32u;
        VkBuffer st; VkDeviceMemory sm;
        makeBuffer(bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                   VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, st, sm);
        VkCommandBuffer c = beginOnce();
        VkBufferCopy rg{0, 0, bytes};
        vkCmdCopyBuffer(c, partBuf_[parity_], st, 1, &rg);
        endOnce(c);
        void* p; vkMapMemory(dev_, sm, 0, bytes, 0, &p);
        out.resize((size_t)count * 8);
        std::memcpy(out.data(), p, (size_t)bytes);
        vkUnmapMemory(dev_, sm);
        vkDestroyBuffer(dev_, st, nullptr); vkFreeMemory(dev_, sm, nullptr);
    }

    // Overwrite the current state from the CPU (testing / reset).
    void upload(const std::vector<float>& data)
    {
        const VkDeviceSize bytes = (VkDeviceSize)count * 32u;
        VkBuffer st; VkDeviceMemory sm;
        makeBuffer(bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                   VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, st, sm);
        void* p; vkMapMemory(dev_, sm, 0, bytes, 0, &p);
        std::memcpy(p, data.data(), (size_t)bytes);
        vkUnmapMemory(dev_, sm);
        VkCommandBuffer c = beginOnce();
        VkBufferCopy rg{0, 0, bytes};
        vkCmdCopyBuffer(c, st, partBuf_[parity_], 1, &rg);
        endOnce(c);
        vkDestroyBuffer(dev_, st, nullptr); vkFreeMemory(dev_, sm, nullptr);
    }

    std::vector<float> makeInitialState() const
    {
        std::vector<float> d((size_t)count * 8, 0.0f);
        std::mt19937 rng(12345u);                              // fixed seed -> repeatable start
        std::uniform_real_distribution<float> jit(-0.05f, 0.05f);
        const float s  = 2.0f * radius * 1.02f;                // lattice spacing (just above contact)
        const float lo = -halfBox + radius, hi = halfBox - radius;
        const int   na = std::max(1, (int)std::floor((hi - lo) / s) + 1);
        for (uint32_t n = 0; n < count; ++n) {
            const int ix = n % na, iy = (n / na) % na, iz = n / (na * na);
            float x = lo + ix * s + jit(rng) * s;
            float y = lo + iy * s + jit(rng) * s;
            float z = hi - iz * s + jit(rng) * s;              // fill from the top: a column that falls
            d[n * 8 + 0] = std::clamp(x, lo, hi);
            d[n * 8 + 1] = std::clamp(y, lo, hi);
            d[n * 8 + 2] = std::clamp(z, lo, hi);
        }
        return d;
    }

    uint32_t currentParity() const { return parity_; }

    void destroy()
    {
        if (!dev_) return;
        vkDeviceWaitIdle(dev_);
        if (hasGraphics_) {
            vkDestroyPipeline(dev_, gfxPipeline_, nullptr);
            vkDestroyPipelineLayout(dev_, gfxLayout_, nullptr);
            vkDestroyDescriptorPool(dev_, gfxPool_, nullptr);
            vkDestroyDescriptorSetLayout(dev_, gfxSetLayout_, nullptr);
        }
        if (queryPool_) vkDestroyQueryPool(dev_, queryPool_, nullptr);
        for (auto p : kernels_) vkDestroyPipeline(dev_, p, nullptr);
        vkDestroyPipelineLayout(dev_, computeLayout_, nullptr);
        vkDestroyDescriptorPool(dev_, computePool_, nullptr);
        vkDestroyDescriptorSetLayout(dev_, computeSetLayout_, nullptr);
        for (int i = 0; i < 6; ++i) { vkDestroyBuffer(dev_, buf_[i], nullptr); vkFreeMemory(dev_, mem_[i], nullptr); }
        dev_ = VK_NULL_HANDLE;
    }

private:
    enum Kernel { kClear, kCount, kScan, kAddSums, kScatter, kSortCells, kPhysics, kKernelCount };
    struct PushParams {
        float dt; uint32_t count, cells, padded;
        float radius, cellSize, halfBox, stiffness;
        float damping, gravity, restitution; uint32_t scanMode;
    };

    VkPhysicalDevice phys_ = VK_NULL_HANDLE; VkDevice dev_ = VK_NULL_HANDLE; VkQueue queue_ = VK_NULL_HANDLE;
    uint32_t qFamily_ = 0; VkCommandPool pool_ = VK_NULL_HANDLE; std::string shaderDir_;
    uint32_t frames_ = 2, numBlocks_ = 1, parity_ = 0;
    VkPhysicalDeviceMemoryProperties memProps_{};

    // buf_[0..1] = particle ping/pong, [2] cellStart, [3] cellCursor, [4] sortedIdx, [5] blockSums
    VkBuffer buf_[6]{}; VkDeviceMemory mem_[6]{};
    VkBuffer partBuf_[2]{};

    VkDescriptorSetLayout computeSetLayout_ = VK_NULL_HANDLE; VkDescriptorPool computePool_ = VK_NULL_HANDLE;
    VkDescriptorSet computeSets_[2]{}; VkPipelineLayout computeLayout_ = VK_NULL_HANDLE;
    std::array<VkPipeline, kKernelCount> kernels_{};

    bool hasGraphics_ = false;
    VkDescriptorSetLayout gfxSetLayout_ = VK_NULL_HANDLE; VkDescriptorPool gfxPool_ = VK_NULL_HANDLE;
    VkDescriptorSet gfxSets_[2]{}; VkPipelineLayout gfxLayout_ = VK_NULL_HANDLE; VkPipeline gfxPipeline_ = VK_NULL_HANDLE;

    VkQueryPool queryPool_ = VK_NULL_HANDLE; bool haveTimestamps_ = false;
    uint32_t validBits_ = 0; double tsPeriodNs_ = 1.0; bool frameTimed_[8]{};

    static void check(VkResult r, const char* what) {
        if (r != VK_SUCCESS) throw std::runtime_error(std::string("ParticleSystem: ") + what + " failed (" + std::to_string(r) + ")");
    }
    uint32_t findMem(uint32_t bits, VkMemoryPropertyFlags f) const {
        for (uint32_t i = 0; i < memProps_.memoryTypeCount; ++i)
            if ((bits & (1u << i)) && (memProps_.memoryTypes[i].propertyFlags & f) == f) return i;
        throw std::runtime_error("ParticleSystem: no suitable memory type");
    }
    void makeBuffer(VkDeviceSize size, VkBufferUsageFlags usage, VkMemoryPropertyFlags props,
                    VkBuffer& b, VkDeviceMemory& m) {
        VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        bi.size = size; bi.usage = usage; bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        check(vkCreateBuffer(dev_, &bi, nullptr, &b), "create buffer");
        VkMemoryRequirements mr; vkGetBufferMemoryRequirements(dev_, b, &mr);
        VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        ai.allocationSize = mr.size; ai.memoryTypeIndex = findMem(mr.memoryTypeBits, props);
        check(vkAllocateMemory(dev_, &ai, nullptr, &m), "allocate memory");
        vkBindBufferMemory(dev_, b, m, 0);
    }
    VkCommandBuffer beginOnce() {
        VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        ai.commandPool = pool_; ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY; ai.commandBufferCount = 1;
        VkCommandBuffer c; vkAllocateCommandBuffers(dev_, &ai, &c);
        VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        vkBeginCommandBuffer(c, &bi);
        return c;
    }
    void endOnce(VkCommandBuffer c) {
        vkEndCommandBuffer(c);
        VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        si.commandBufferCount = 1; si.pCommandBuffers = &c;
        vkQueueSubmit(queue_, 1, &si, VK_NULL_HANDLE);
        vkQueueWaitIdle(queue_);
        vkFreeCommandBuffers(dev_, pool_, 1, &c);
    }
    VkShaderModule loadModule(const std::string& file) {
        std::ifstream f(shaderDir_ + "/" + file, std::ios::ate | std::ios::binary);
        if (!f.is_open()) throw std::runtime_error("ParticleSystem: cannot open " + shaderDir_ + "/" + file);
        size_t n = (size_t)f.tellg(); std::vector<char> code(n);
        f.seekg(0); f.read(code.data(), n);
        VkShaderModuleCreateInfo ci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        ci.codeSize = n; ci.pCode = reinterpret_cast<const uint32_t*>(code.data());
        VkShaderModule m; check(vkCreateShaderModule(dev_, &ci, nullptr, &m), file.c_str());
        return m;
    }

    void createBuffers() {
        const VkBufferUsageFlags ssbo = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT |
                                        VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
        const VkDeviceSize pBytes = (VkDeviceSize)count * 32u;
        const VkDeviceSize sizes[6] = {pBytes, pBytes, (VkDeviceSize)padded * 4u, (VkDeviceSize)padded * 4u,
                                       (VkDeviceSize)count * 4u, 1024u * 4u};
        for (int i = 0; i < 6; ++i)
            makeBuffer(sizes[i], ssbo, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, buf_[i], mem_[i]);
        partBuf_[0] = buf_[0]; partBuf_[1] = buf_[1];
    }

    void createComputeObjects() {
        std::array<VkDescriptorSetLayoutBinding, 6> b{};
        for (uint32_t i = 0; i < 6; ++i) {
            b[i].binding = i; b[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            b[i].descriptorCount = 1; b[i].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
        }
        VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        li.bindingCount = 6; li.pBindings = b.data();
        check(vkCreateDescriptorSetLayout(dev_, &li, nullptr, &computeSetLayout_), "compute set layout");

        VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 12};
        VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        pi.maxSets = 2; pi.poolSizeCount = 1; pi.pPoolSizes = &ps;
        check(vkCreateDescriptorPool(dev_, &pi, nullptr, &computePool_), "compute pool");
        VkDescriptorSetLayout ls[2] = {computeSetLayout_, computeSetLayout_};
        VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ai.descriptorPool = computePool_; ai.descriptorSetCount = 2; ai.pSetLayouts = ls;
        check(vkAllocateDescriptorSets(dev_, &ai, computeSets_), "compute sets");

        // Two descriptor sets implement the ping-pong swap: (A,B) and (B,A).
        for (uint32_t p = 0; p < 2; ++p) {
            VkBuffer use[6] = {buf_[p], buf_[1 - p], buf_[2], buf_[3], buf_[4], buf_[5]};
            VkDescriptorBufferInfo bi[6]; VkWriteDescriptorSet w[6]{};
            for (uint32_t i = 0; i < 6; ++i) {
                bi[i] = {use[i], 0, VK_WHOLE_SIZE};
                w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET; w[i].dstSet = computeSets_[p];
                w[i].dstBinding = i; w[i].descriptorCount = 1;
                w[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER; w[i].pBufferInfo = &bi[i];
            }
            vkUpdateDescriptorSets(dev_, 6, w, 0, nullptr);
        }

        VkPushConstantRange pcr{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(PushParams)};
        VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pl.setLayoutCount = 1; pl.pSetLayouts = &computeSetLayout_;
        pl.pushConstantRangeCount = 1; pl.pPushConstantRanges = &pcr;
        check(vkCreatePipelineLayout(dev_, &pl, nullptr, &computeLayout_), "compute pipeline layout");

        const char* names[kKernelCount] = {"clear_comp.spv", "count_comp.spv", "scan_comp.spv", "addsums_comp.spv",
                                           "scatter_comp.spv", "sortcells_comp.spv", "physics_comp.spv"};
        for (int k = 0; k < kKernelCount; ++k) {
            VkShaderModule m = loadModule(names[k]);
            VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
            ci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
            ci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT; ci.stage.module = m; ci.stage.pName = "main";
            ci.layout = computeLayout_; ci.basePipelineIndex = -1;
            check(vkCreateComputePipelines(dev_, VK_NULL_HANDLE, 1, &ci, nullptr, &kernels_[k]), names[k]);
            vkDestroyShaderModule(dev_, m, nullptr);
        }
    }

    void uploadInitialState() {
        // The ONLY CPU -> GPU transfer of particle data in the whole program.
        std::vector<float> init = makeInitialState();
        const VkDeviceSize bytes = (VkDeviceSize)count * 32u;
        VkBuffer st; VkDeviceMemory sm;
        makeBuffer(bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                   VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, st, sm);
        void* p; vkMapMemory(dev_, sm, 0, bytes, 0, &p);
        std::memcpy(p, init.data(), (size_t)bytes);
        vkUnmapMemory(dev_, sm);
        VkCommandBuffer c = beginOnce();
        VkBufferCopy rg{0, 0, bytes};
        vkCmdCopyBuffer(c, st, buf_[0], 1, &rg);
        vkCmdCopyBuffer(c, st, buf_[1], 1, &rg);
        for (int i = 2; i < 6; ++i) vkCmdFillBuffer(c, buf_[i], 0, VK_WHOLE_SIZE, 0);
        endOnce(c);
        vkDestroyBuffer(dev_, st, nullptr); vkFreeMemory(dev_, sm, nullptr);
    }

    void createTimestamps() {
        uint32_t n = 0; vkGetPhysicalDeviceQueueFamilyProperties(phys_, &n, nullptr);
        std::vector<VkQueueFamilyProperties> qf(n);
        vkGetPhysicalDeviceQueueFamilyProperties(phys_, &n, qf.data());
        validBits_ = qf[qFamily_].timestampValidBits;
        VkPhysicalDeviceProperties props; vkGetPhysicalDeviceProperties(phys_, &props);
        tsPeriodNs_ = props.limits.timestampPeriod;
        if (validBits_ == 0) return;                       // no timestamp support on this queue
        VkQueryPoolCreateInfo qi{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        qi.queryType = VK_QUERY_TYPE_TIMESTAMP; qi.queryCount = frames_ * 2;
        check(vkCreateQueryPool(dev_, &qi, nullptr, &queryPool_), "query pool");
        haveTimestamps_ = true;
    }

    // ---- recording helpers --------------------------------------------------
    static void barrier(VkCommandBuffer cmd, VkPipelineStageFlags2 ss, VkAccessFlags2 sa,
                        VkPipelineStageFlags2 ds, VkAccessFlags2 da) {
        VkMemoryBarrier2 mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
        mb.srcStageMask = ss; mb.srcAccessMask = sa; mb.dstStageMask = ds; mb.dstAccessMask = da;
        VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
        dep.memoryBarrierCount = 1; dep.pMemoryBarriers = &mb;
        vkCmdPipelineBarrier2(cmd, &dep);
    }
    // compute -> compute dependency between two dispatches (the "pipeline memory barrier")
    static void computeBarrier(VkCommandBuffer cmd) {
        barrier(cmd, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
    }
    void push(VkCommandBuffer cmd, uint32_t scanMode) {
        PushParams pp{dt, count, cellsPerAxis, padded, radius, cellSize, halfBox,
                      stiffness, damping, gravity, restitution, scanMode};
        vkCmdPushConstants(cmd, computeLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pp), &pp);
    }
    void run(VkCommandBuffer cmd, Kernel k, uint32_t groups) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, kernels_[k]);
        vkCmdDispatch(cmd, groups, 1, 1);
        computeBarrier(cmd);                               // next dispatch sees this one's writes
    }
};
