#define GLFW_INCLUDE_VULKAN // tells GLFW to automatically include Vulkan headers
#define GLM_FORCE_RADIANS // forces GLM functions like rotate/perspective to always use radians (must be defined BEFORE glm.hpp)
#define GLM_FORCE_DEPTH_ZERO_TO_ONE // makes GLM use Vulkan's 0.0 to 1.0 depth range instead of OpenGL's -1.0 to 1.0
#define GLM_ENABLE_EXPERIMENTAL // unlocks experimental GLM headers like glm/gtx/hash.hpp
#include <glm/glm.hpp> // core GLM vector and matrix math
#include <glm/gtc/matrix_transform.hpp> // model/view/projection matrix helpers (rotate, lookAt, perspective)
#include <glm/gtc/type_ptr.hpp> // lets us convert raw float arrays into glm::mat4 using glm::make_mat4
#include <glm/gtx/hash.hpp> // lets us hash glm::vec2/vec3 for std::unordered_map
#include <filesystem> // modern C++ path handling (std::filesystem::path) for loading files safely
#include <array> // fixed-size arrays (used for Vulkan descriptor bindings, attachments, etc.)
#include <GLFW/glfw3.h> // window creation and input handling
#define STB_IMAGE_IMPLEMENTATION // compiles the stb_image function bodies in this file
#include "stb_image.h" // decodes PNG/JPEG bytes into raw RGBA pixels
#include <chrono> //for keeping track of time
#include <iostream> // console logging (std::cout / std::cerr)
#include <stdexcept> // std::runtime_error for throwing clean error messages
#include <cstdlib> // EXIT_SUCCESS / EXIT_FAILURE
#include <vector> // dynamic arrays (vertices, indices, swapchain images, etc.)
#include <cstring> // memcpy and strcmp
#include <map> // ordered map (used in the commented-out GPU scoring tutorial)
#include <optional> // std::optional for values that might or might not exist (like queue family indices)
#include <set> // std::set for deduplicating queue families and checking required extensions
#include <string> // std::string
#include <algorithm> // std::clamp and std::max
#include <limits> // std::numeric_limits for checking swapchain extent max value
#include <cstdint> // fixed-width integers like uint32_t, uint8_t
#include <fstream> // file reading for compiled SPIR-V shaders
#include <fastgltf/core.hpp> // core fastgltf parser and file loading
#include <fastgltf/types.hpp> // fastgltf data types (Asset, Mesh, Node, Image, etc.)
#include <fastgltf/tools.hpp> // helper iterators (iterateSceneNodes, iterateAccessor, visitor)
#include <fastgltf/glm_element_traits.hpp> // teaches fastgltf how to read directly into glm::vec2 / glm::vec3
#include <unordered_map> // for vertex deduplication
#include <cmath> // std::floor, std::log2, std::sin

// Extension function loader: Vulkan doesn't automatically load debug messenger creation, so we look up its address manually
VkResult CreateDebugUtilsMessengerEXT(VkInstance instance, const VkDebugUtilsMessengerCreateInfoEXT* pCreateInfo, const VkAllocationCallbacks* pAllocator, VkDebugUtilsMessengerEXT* pDebugMessenger){
    auto func = (PFN_vkCreateDebugUtilsMessengerEXT) vkGetInstanceProcAddr(instance, "vkCreateDebugUtilsMessengerEXT"); // fetch function pointer from Vulkan instance

    if (func != nullptr){ // if the extension function exists
        return func(instance, pCreateInfo, pAllocator, pDebugMessenger); // call it to create the debug messenger
    }
    else{
        return VK_ERROR_EXTENSION_NOT_PRESENT; // extension wasn't enabled or isn't supported
    }
}

// Extension function loader: manually looks up and calls the debug messenger destructor
void DestroyDebugUtilsMessengerEXT(VkInstance instance, VkDebugUtilsMessengerEXT debugMessenger, const VkAllocationCallbacks* pAllocator ){
    auto func = (PFN_vkDestroyDebugUtilsMessengerEXT) vkGetInstanceProcAddr(instance, "vkDestroyDebugUtilsMessengerEXT"); // fetch destructor pointer
    if (func != nullptr){ // only call if found
        func(instance, debugMessenger, pAllocator); // destroy the debug messenger
    }
}

struct Vertex{
    glm::vec3 pos; // changed vec2 to vec3 for 3D coordinates
    glm::vec3 color; // RGB vertex color
    glm::vec2 texCoord; // UV texture coordinates

    // Equality operator so Vertex can be used as a key in std::unordered_map
    bool operator == (const Vertex& other) const{
        return pos == other.pos && color == other.color && texCoord == other.texCoord;
    }

    //tells vulkan how much memory to step forward for each new vertex
    static VkVertexInputBindingDescription getBindingDescription(){
        VkVertexInputBindingDescription bindingDescription{}; // zero-initialize struct
        bindingDescription.binding = 0; // index of this vertex buffer binding
        bindingDescription.stride = sizeof(Vertex); // byte distance between consecutive vertices
        bindingDescription.inputRate = VK_VERTEX_INPUT_RATE_VERTEX; // move to next data entry after each vertex (not per instance)
        return bindingDescription;
    }

    //tells Vulkan how to extract the position and color from the memory chunk
    static std::array<VkVertexInputAttributeDescription, 3> getAttributeDescription(){ //changed the array size to upgrade the geometry
        std::array<VkVertexInputAttributeDescription, 3> attributeDescriptions{}; // 3 attributes: pos, color, texCoord

        //Attribute 0 : Position (Matches 'layout(location = 0)' in the vertex shader)
        attributeDescriptions[0].binding = 0; // comes from binding 0
        attributeDescriptions[0].location = 0; // shader location 0
        //attributeDescriptions[0].format = VK_FORMAT_R32G32_SFLOAT ;// a 2D float vector
        attributeDescriptions[0].format = VK_FORMAT_R32G32B32_SFLOAT; // position now has 3 floats :x,y,z
        attributeDescriptions[0].offset = offsetof(Vertex, pos); // byte offset of 'pos' inside Vertex

        //Attribute 1: Color(Matches 'layout(location = 1)' in the vertex shader)
        attributeDescriptions[1].binding = 0; // comes from binding 0
        attributeDescriptions[1].location = 1; // shader location 1
        attributeDescriptions[1].format = VK_FORMAT_R32G32B32_SFLOAT; // a 3D float vector
        attributeDescriptions[1].offset = offsetof(Vertex, color); // byte offset of 'color' inside Vertex

        //Attribute 2 : Texture coordinates (UVs)
        attributeDescriptions[2].binding = 0; // comes from binding 0
        attributeDescriptions[2].location = 2; //matches layout (location 2) in shader
        attributeDescriptions[2].format = VK_FORMAT_R32G32_SFLOAT; // a 2D float vector (U, V)
        attributeDescriptions[2].offset = offsetof(Vertex, texCoord); // byte offset of 'texCoord' inside Vertex
        return attributeDescriptions;
    }
};

// Custom hash specialization so std::unordered_map<Vertex, uint32_t> knows how to hash a Vertex
namespace std{
    template<> struct hash<Vertex>{
        size_t operator()(Vertex const& vertex) const{
            return ((hash<glm::vec3>()(vertex.pos) ^
                   (hash<glm::vec3>()(vertex.color) << 1)) >> 1) ^
                   (hash<glm::vec2>()(vertex.texCoord) << 1); // combines hashes of pos, color, and texCoord
        }
    };
}

/*const std::vector<Vertex> vertices ={

     // Position     //color           //TexCoord(UV)
    {{-0.5f,-0.5f},{1.0f,0.0f, 0.0f}, {0.0f, 0.0f}}, //top left
    {{0.5f,-0.5f}, {0.0f,1.0f,0.0f},  {1.0f, 0.0f}}, //top right
    {{0.5f,0.5f},  {0.0f,0.0f,1.0f},  {1.0f ,1.0f}},  //bottom right
    {{-0.5f,0.5f}, {1.0f,1.0f,1.0f},  {0.0f, 1.0f}}  // bottom left
};

const std::vector<uint16_t> indices = {
    0,1,2,
    2,3,0
};*/

// Data sent to the vertex shader every frame (Model-View-Projection matrices)
struct UniformBufferObject {
    glm::mat4 model; // moves/rotates/scales object in world space
    glm::mat4 view; // positions and orients the camera
    glm::mat4 proj; // applies 3D perspective projection
};

class Application {
public:
    const uint32_t WIDTH = 800; // initial window width in pixels
    const uint32_t HEIGHT = 600; // initial window height in pixels
    const std::vector<const char*> validationLayers = {
        "VK_LAYER_KHRONOS_validation" // standard Vulkan error-checking layer
    };

    const std::vector<const char*> deviceExtensions = {
        VK_KHR_SWAPCHAIN_EXTENSION_NAME // required GPU extension to present images to a window
    };

#ifdef NDEBUG
    const bool enableValidationLayers = false; // disable validation overhead in Release builds
#else
    const bool enableValidationLayers = true; // enable validation checks in Debug builds
#endif

    // Main lifecycle entry point of the engine
    void run(){
        initWindow(); // create OS window via GLFW
        initVulkan(); // initialize all Vulkan objects, load model & texture
        mainloop(); // render frames until window is closed
        cleanup(); // safely destroy all Vulkan & GLFW resources
    }

private:
    GLFWwindow* window; // handle to the GLFW window
    VkInstance instance; // connection between our app and the Vulkan library
    VkSurfaceKHR surface; // abstract window surface Vulkan renders onto
    VkDebugUtilsMessengerEXT debugMessenger; // receives validation layer warnings/errors
    VkPhysicalDevice physicalDevice = VK_NULL_HANDLE; // the physical GPU we picked
    VkDevice device; // logical interface to the chosen GPU
    VkQueue graphicsQueue; // queue for submitting draw/transfer commands
    VkQueue presentQueue; // queue for presenting finished images to the monitor
    VkSwapchainKHR swapChain; // chain of screen images waiting to be shown
    std::vector<VkImage> swapChainImages; // actual image handles owned by the swapchain
    VkFormat swapChainImageFormat; // pixel format of swapchain images (e.g. BGRA8 SRGB)
    VkExtent2D swapChainExtent; // width & height of swapchain images
    std::vector<VkImageView> swapChainImageViews; // views describing how to access each swapchain image
    VkPipelineLayout pipelineLayout; // defines uniforms/descriptors passed to shaders
    std::vector<VkBuffer> uniformBuffers; // one UBO buffer per swapchain image
    std::vector<VkDeviceMemory> uniformBuffersMemory; // GPU memory backing each UBO buffer
    VkDescriptorPool descriptorPool; // pool that allocates descriptor sets
    std::vector<void*> uniformBuffersMapped; // persistently mapped CPU pointers to write UBO data fast
    VkDescriptorSetLayout descriptorSetLayout; // blueprint of shader bindings (binding 0 = UBO, binding 1 = texture)
    std::vector<VkDescriptorSet> descriptorSets; // actual bound descriptors (one per swapchain image)
    VkImage textureImage; // GPU image holding the model's texture
    uint32_t mipLevels; // number of mipmap levels generated for the texture
    VkDeviceMemory textureImageMemory; // GPU memory backing textureImage
    VkImageView textureImageView; // image view for shaders to sample textureImage
    VkSampler textureSampler; // filtering/wrapping rules for sampling textures
    VkRenderPass renderPass; // describes color, depth, and MSAA resolve attachments
    VkPipeline graphicsPipeline; // compiled shaders + fixed-function state (rasterizer, depth test, etc.)
    std::vector<VkFramebuffer> swapChainFramebuffers; // binds attachments to each swapchain image
    VkCommandPool commandPool; // memory pool for allocating command buffers
    VkCommandBuffer commandBuffer; // recorded list of GPU draw commands
    VkSemaphore imageAvailableSemaphore; // GPU signal: swapchain image is ready to draw into
    VkSemaphore renderFinishedSemaphore; // GPU signal: rendering finished, ready to present
    VkFence inFlightFence; // CPU-GPU sync: stops CPU from overwriting commands while GPU is still drawing
    VkBuffer vertexBuffer; // GPU-local buffer holding all model vertices
    VkDeviceMemory vertexBufferMemory; // GPU memory backing vertexBuffer
    VkBuffer indexBuffer; // GPU-local buffer holding all triangle indices
    VkDeviceMemory indexBufferMemory; // GPU memory backing indexBuffer
    VkImage depthImage; // depth buffer image (Z-buffer)
    VkDeviceMemory depthImageMemory; // GPU memory backing depthImage
    VkImageView depthImageView; // view into depthImage
    std::vector<Vertex> vertices; // CPU-side list of loaded model vertices
    std::vector<uint32_t> indices; // upgraded from 16 to 32 because 3D
    bool framebufferResized = false; // flag set by GLFW callback when the window size changes
    VkSampleCountFlagBits msaaSamples = VK_SAMPLE_COUNT_1_BIT; // MSAA sample count supported by our GPU
    VkImage colorImage; // multisampled offscreen color target for MSAA
    VkDeviceMemory colorImageMemory; // GPU memory backing colorImage
    VkImageView colorImageView; // view into colorImage
    fastgltf::Asset gltfAsset; // holds the parsed glTF/glb scene, meshes, materials, and image data
    // Camera state (Y-up to match glTF)
glm::vec3 cameraPos   = glm::vec3(0.0f, 0.0f, 4.0f);  // starting camera position in world space
glm::vec3 cameraFront = glm::vec3(0.0f, 0.0f, -1.0f); // direction the camera is currently looking
glm::vec3 cameraUp    = glm::vec3(0.0f, 1.0f, 0.0f);  // world up vector (Y-up)

float yaw   = -90.0f; // horizontal angle in degrees (-90 points straight down -Z)
float pitch = 0.0f;   // vertical angle in degrees (0 = level horizon)

// Mouse tracking state
float lastX = WIDTH / 2.0f;  // previous mouse X position
float lastY = HEIGHT / 2.0f; // previous mouse Y position
bool firstMouse = true;      // prevents a sudden camera snap on the very first mouse movement

// Frame timing (keeps movement speed consistent regardless of FPS)
float deltaTime = 0.0f;     // seconds elapsed between the previous frame and current frame
float lastFrameTime = 0.0f; // timestamp of the previous frame


    // Holds indices of GPU queue families we need
    struct QueueFamilyIndices{
        std::optional<uint32_t> graphicsFamily; // queue index capable of graphics/draw commands
        std::optional<uint32_t> presentFamily; // queue index capable of presenting to our window surface
        bool isComplete(){
            return graphicsFamily.has_value() && presentFamily.has_value(); // true when both queues were found
        }
    };

    // Holds what the GPU + window surface support for creating a swapchain
    struct SwapChainSupportDetails{
        VkSurfaceCapabilitiesKHR capabilities; // min/max image count and resolution limits
        std::vector<VkSurfaceFormatKHR> formats; // supported pixel formats & color spaces
        std::vector<VkPresentModeKHR> presentModes; // supported V-sync / buffering modes
    };

    // Reads a binary file (like compiled .spv shaders) into a byte vector
    static std::vector<char> readFile(const std::string& filename){
        std::ifstream file(filename, std::ios::ate | std::ios::binary);
        //binary means read it as raw data , not as text
        //ate means start at the End of the file (so we know its size immediately)
        if (!file.is_open()){
            throw std::runtime_error("failed to open file");
        }
        size_t fileSize = (size_t) file.tellg(); // current position at end == total file size in bytes
        std::vector<char> buffer(fileSize); // allocate exact byte buffer

        file.seekg(0); // Jump back to the beginning of the file and read it all at once
        file.read(buffer.data(), fileSize); // read raw bytes into buffer
        file.close(); // close file handle

        return buffer;
    }

    // Wraps raw SPIR-V bytecode into a Vulkan VkShaderModule object
    VkShaderModule createShaderModule(const std::vector<char>& code){
        VkShaderModuleCreateInfo createInfo{}; // zero-initialize
        createInfo.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
        createInfo.codeSize = code.size(); // size in bytes
        createInfo.pCode = reinterpret_cast<const uint32_t*>(code.data()); // Vulkan expects uint32_t pointer

        VkShaderModule shaderModule;
        if (vkCreateShaderModule(device, &createInfo, nullptr, &shaderModule) != VK_SUCCESS){
            throw std::runtime_error("failed to create shader Module");
        }
        return shaderModule;
    }

    // Called automatically by GLFW whenever the window is resized
    static void framebufferResizeCallback(GLFWwindow* window, int width, int height){
        auto app = reinterpret_cast<Application*>(glfwGetWindowUserPointer(window)); // retrieve 'this' Application pointer
        // Called automatically by GLFW whenever the mouse moves
             app->framebufferResized = true; // mark swapchain as needing recreation
    }

    static void mouseCallback(GLFWwindow* window, double xposIn, double yposIn) {
    auto app = reinterpret_cast<Application*>(glfwGetWindowUserPointer(window)); // get 'this' Application pointer

    float xpos = static_cast<float>(xposIn);
    float ypos = static_cast<float>(yposIn);

    // On the first mouse event, sync lastX/lastY so the camera doesn't violently jump
    if (app->firstMouse) {
        app->lastX = xpos;
        app->lastY = ypos;
        app->firstMouse = false;
    }

    float xoffset = xpos - app->lastX; // positive when moving mouse right
    float yoffset = app->lastY - ypos; // reversed because screen Y coordinates go from top to bottom
    app->lastX = xpos;
    app->lastY = ypos;

    const float sensitivity = 0.1f; // mouse look speed (lower = slower)
    xoffset *= sensitivity;
    yoffset *= sensitivity;

    app->yaw   += xoffset; // turn left/right
    app->pitch += yoffset; // look up/down

    // Clamp pitch so looking straight up/down doesn't flip the camera upside down
    app->pitch = std::clamp(app->pitch, -89.0f, 89.0f);

    // Convert spherical angles (yaw, pitch) into a 3D unit direction vector
    glm::vec3 direction;
    direction.x = std::cos(glm::radians(app->yaw)) * std::cos(glm::radians(app->pitch));
    direction.y = std::sin(glm::radians(app->pitch));
    direction.z = std::sin(glm::radians(app->yaw)) * std::cos(glm::radians(app->pitch));
    app->cameraFront = glm::normalize(direction);
}
   
    void initWindow(){

    // Print exact GLFW error messages instead of silently returning false
    glfwSetErrorCallback([](int code, const char* desc) {
        std::cerr << "GLFW error (" << code << "): " << desc << std::endl;
    });

    // RenderDoc strips VK_KHR_wayland_surface, so switch to X11 (XWayland) when capturing
    if (std::getenv("ENABLE_VULKAN_RENDERDOC_CAPTURE") != nullptr &&
        glfwPlatformSupported(GLFW_PLATFORM_X11)) {
        glfwInitHint(GLFW_PLATFORM, GLFW_PLATFORM_X11);
    }

     if (!glfwInit()) { // start up GLFW
            throw std::runtime_error("Failed to initialize GLFW!");
        }
        //integrating GLFW
        glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API); // tell GLFW not to create an OpenGL context
        // glfwWindowHint(GLFW_RESIZABLE,GLFW_FALSE); for resizing window
        window = glfwCreateWindow(WIDTH, HEIGHT, "Vulkan", nullptr, nullptr); // create the actual window
        if (!window) {
            glfwTerminate();
            throw std::runtime_error("Failed to create GLFW window!");
        }
        glfwSetWindowUserPointer(window, this); // attach this Application instance to the window
        glfwSetFramebufferSizeCallback(window, framebufferResizeCallback); // register resize callback
        glfwSetCursorPosCallback(window, mouseCallback); // trigger mouseCallback whenever the cursor moves
        glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_DISABLED); // hide and lock cursor to the window for FPS look 
    }

    // Searches candidate image formats and returns the first one supported by our GPU with the required features
    VkFormat findSupportedFormat(const std::vector<VkFormat>& candidates, VkImageTiling tiling, VkFormatFeatureFlags features){
        for (VkFormat format : candidates){
            VkFormatProperties props;
            vkGetPhysicalDeviceFormatProperties(physicalDevice, format, &props); // query GPU support for this format

            if (tiling == VK_IMAGE_TILING_LINEAR && (props.linearTilingFeatures & features) == features){
                return format; // supported with linear tiling
            }
            else if (tiling == VK_IMAGE_TILING_OPTIMAL && (props.optimalTilingFeatures & features) == features){
                return format; // supported with optimal GPU tiling
            }
        }
        throw std::runtime_error("failed to find supported format");
    }

    // Picks the best depth buffer format available on this GPU
    VkFormat findDepthFormat(){
        return findSupportedFormat(
            {VK_FORMAT_D32_SFLOAT, VK_FORMAT_D32_SFLOAT_S8_UINT, VK_FORMAT_D24_UNORM_S8_UINT}, // preferred formats in order
            VK_IMAGE_TILING_OPTIMAL,
            VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT);
    }

    // Initializes every Vulkan subsystem in dependency order
    void initVulkan(){
        createInstance(); // 1. create Vulkan instance
        setupDebugMessenger(); // 2. hook up validation callback
        createSurface(); // 3. connect Vulkan to GLFW window
        pickPhysicalDevice(); // 4. pick a GPU + max MSAA sample count
        createLogicalDevice(); // 5. create logical device & fetch queues
        createSwapChain(); // 6. create screen image swapchain
        createImageViews(); // 7. create views for swapchain images
        createRenderPass(); // 8. configure color + depth + MSAA resolve render pass
        createDescriptorSetLayout(); // 9. define shader uniform/texture binding layout
        createGraphicsPipeline(); // 10. load shaders & build graphics pipeline
        createColorResources(); // 11. create MSAA color image
        createDepthResources(); // 12. create MSAA depth image
        createFramebuffers(); // 13. bind color, depth, and swapchain images into framebuffers
        createCommandPool(); // 14. create command pool for GPU commands
        loadModel(); // 15. parse glTF file and populate vertices/indices + gltfAsset
        createVertexBuffer(); // 16. upload vertices to fast GPU-local memory
        createIndexBuffer(); // 17. upload indices to fast GPU-local memory
        createUniformBuffers(); // 18. create mapped UBO buffers for MVP matrices
        createTextureImage(); // rearranged the messed up order (which caused the error) - decodes texture from gltfAsset
        createTextureImageView(); // 20. create image view for the texture
        createTextureSampler(); // 21. create sampler for texture filtering/mipmaps
        createDescriptorPool(); // 22. create pool to allocate descriptor sets
        createDescriptorSets(); // 23. connect UBOs and texture to shader bindings
        createCommandBuffer(); // 24. allocate main draw command buffer
        createSyncObjects(); // 25. create semaphores and fence for frame synchronization
    }

    /* void pickPhysicalDevice(){
        uint32_t deviceCount = 0;
        std::multimap<int, VkPhysicalDevice> candidates;
        for(const auto& device : devices){
            int score = rateDeviceSuitability(device);
            candidates.insert(std::make_pair(score, device));
        }
        if ( candidates.rbegin()->first > 0){
            physicalDevice = candidates.rbegin()->second;
        }
        else{
            throw std::runtime_error("failed to find a suitable GPU!");
        }
       vkEnumeratePhysicalDevices(instance, &deviceCount, nullptr);
        if (deviceCount ==0){
            throw std::runtime_error("failed to find GPUs with Vulkan support");
        }
        std::vector<VkPhysicalDevice> devices(deviceCount);
        vkEnumeratePhysicalDevices(instance, &deviceCount, devices.data());
          for (const auto& device : devices){
            if (isDeviceSuitable(device)){
                physicalDevice = device;
                break;
            }
        }
        if (physicalDevice == VK_NULL_HANDLE){
            throw std::runtime_error("failed to find any suitable Gpu!");
        }
    }
   int rateDeviceSuitability(VkPhysicalDevice device){
         int score = 0;
          if (deviceProperties.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU){
               score+= 1000;//because discrete gpu have performance advantage
        }
      score += deviceProperties.limits.maxImageDimensions2D;//maximum possible size of textures affects graphics quality
       if (!deviceFeatures.geometryShader){
           return 0;
       }
            return score;
    } */  //This is a robust way to pick a GPU using a scoring system. It checks
                            // device properties and favors dedicated graphics cards (Discrete GPUs)
                            // over integrated graphics, while also checking maximum texture sizes.

    /*bool isDeviceSuitable(VkPhysicalDevice device){
        VkPhysicalDeviceProperties deviceProperties;
        vkGetPhysicalDeviceProperties(device, &deviceProperties);
        VkPhysicalDeviceFeatures deviceFeatures;
        vkGetPhysicalDeviceFeatures(device, &deviceFeatures);

        return deviceProperties.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU &&
               deviceFeatures.geometryShader;

    }*/

    void createSurface(){
        if (glfwCreateWindowSurface(instance, window, nullptr, &surface) != VK_SUCCESS){ // let GLFW create the OS-specific Vulkan surface
            throw std::runtime_error("failed to create a window surfce");
        }
    }

    // Finds the highest MSAA sample count supported by BOTH color and depth buffers on our GPU
    VkSampleCountFlagBits getMaxUsableSampleCount(){
        VkPhysicalDeviceProperties physicalDeviceProperties;
        vkGetPhysicalDeviceProperties(physicalDevice, &physicalDeviceProperties); // query GPU limits
        VkSampleCountFlags counts = physicalDeviceProperties.limits.framebufferColorSampleCounts & physicalDeviceProperties.limits.framebufferDepthSampleCounts; // bitmask of counts supported by both

        if (counts & VK_SAMPLE_COUNT_64_BIT) return VK_SAMPLE_COUNT_64_BIT; // 64x MSAA
        if (counts & VK_SAMPLE_COUNT_32_BIT) return VK_SAMPLE_COUNT_32_BIT; // 32x MSAA
        if (counts & VK_SAMPLE_COUNT_16_BIT) return VK_SAMPLE_COUNT_16_BIT; // 16x MSAA
        if (counts & VK_SAMPLE_COUNT_8_BIT) return VK_SAMPLE_COUNT_8_BIT; // 8x MSAA
        if (counts & VK_SAMPLE_COUNT_4_BIT) return VK_SAMPLE_COUNT_4_BIT; // 4x MSAA
        if (counts & VK_SAMPLE_COUNT_2_BIT) return VK_SAMPLE_COUNT_2_BIT; // 2x MSAA

        return VK_SAMPLE_COUNT_1_BIT; // fallback: no MSAA
    }

    void pickPhysicalDevice(){
        uint32_t deviceCount = 0;
        vkEnumeratePhysicalDevices(instance, &deviceCount, nullptr); // count available Vulkan GPUs
        if (deviceCount == 0){
            throw std::runtime_error("failed to find gpus with Vulkan support!");
        }
        std::vector<VkPhysicalDevice> devices(deviceCount);
        vkEnumeratePhysicalDevices(instance, &deviceCount, devices.data()); // fetch all GPU handles
        for(const auto& device : devices){
            if (isDeviceSuitable(device)){ // pick the first GPU that meets our requirements
                physicalDevice = device;
                msaaSamples = getMaxUsableSampleCount(); // query max MSAA samples for this GPU
                break;
            }
        }
        if (physicalDevice == VK_NULL_HANDLE){
            throw std::runtime_error("failed to find a suitable GPU!");
        }
    }

    QueueFamilyIndices findQueueFamilies(VkPhysicalDevice device){
        QueueFamilyIndices indices;
        uint32_t queueFamilyCount = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(device, &queueFamilyCount, nullptr); // count queue families
        std::vector<VkQueueFamilyProperties> queueFamilies(queueFamilyCount);
        vkGetPhysicalDeviceQueueFamilyProperties(device, &queueFamilyCount, queueFamilies.data()); // fetch properties

        int i = 0;
        for(const auto& queueFamily : queueFamilies){
            if (queueFamily.queueFlags & VK_QUEUE_GRAPHICS_BIT){ // supports drawing/graphics?
                indices.graphicsFamily = i;
            }

            VkBool32 presentSupport = false;
            vkGetPhysicalDeviceSurfaceSupportKHR(device, i, surface, &presentSupport); // supports presenting to window?

            if (presentSupport){
                indices.presentFamily = i;
            }

            if (indices.isComplete()){ // stop early once both are found
                break;
            }
            i++;
        }
        return indices;
    }

    bool checkDeviceExtensionSupport(VkPhysicalDevice device){
        uint32_t extensionCount;
        vkEnumerateDeviceExtensionProperties(device, nullptr, &extensionCount, nullptr); // count supported extensions

        std::vector<VkExtensionProperties> availableExtensions(extensionCount);
        vkEnumerateDeviceExtensionProperties(device, nullptr, &extensionCount, availableExtensions.data()); // fetch extension list

        std::set<std::string> requiredExtensions(deviceExtensions.begin(), deviceExtensions.end());
        //Create a set of extensions we require

        for (const auto& extension : availableExtensions){
            requiredExtensions.erase(extension.extensionName);
        } //Tick them off the list as we find them

        return requiredExtensions.empty(); //If the set is empty we found all of them
    }

    SwapChainSupportDetails querySwapChainSupport(VkPhysicalDevice device){
        SwapChainSupportDetails details;
        uint32_t formatCount;
        vkGetPhysicalDeviceSurfaceCapabilitiesKHR(device, surface, &details.capabilities); // get the supported surface capabilities
        vkGetPhysicalDeviceSurfaceFormatsKHR(device, surface, &formatCount, nullptr); // get the supported surface formats count
        if (formatCount != 0){
            details.formats.resize(formatCount);
            vkGetPhysicalDeviceSurfaceFormatsKHR(device, surface, &formatCount, details.formats.data()); // fetch formats
        }
        uint32_t presentModeCount; //get supported presentation modes
        vkGetPhysicalDeviceSurfacePresentModesKHR(device, surface, &presentModeCount, nullptr); // count present modes
        if (presentModeCount != 0){
            details.presentModes.resize(presentModeCount);
            vkGetPhysicalDeviceSurfacePresentModesKHR(device, surface, &presentModeCount, details.presentModes.data()); // fetch present modes
        }
        return details;
    }

    VkSurfaceFormatKHR chooseSwapSurfaceFormat(const std::vector<VkSurfaceFormatKHR>& availableFormats){
        for (const auto& availableFormat : availableFormats){
            // prefer 8-bit BGRA with sRGB color space for accurate colors
            if (availableFormat.format == VK_FORMAT_B8G8R8A8_SRGB && availableFormat.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR){
                return availableFormat;
            }
        }
        return availableFormats[0]; //if we can't find our favourite , just settle for the first one
    }

    VkPresentModeKHR chooseSwapPresentMode(const std::vector<VkPresentModeKHR>& availablePresentModes){
        for (const auto& availablePresentMode : availablePresentModes){
            if (availablePresentMode == VK_PRESENT_MODE_MAILBOX_KHR){ // triple buffering: low latency, no tearing
                return availablePresentMode;
            }
        }
        return VK_PRESENT_MODE_FIFO_KHR; //if mailbox isn't available(this is standard V-sync)
    }

    VkExtent2D chooseSwapExtent(const VkSurfaceCapabilitiesKHR& capabilities){
        if (capabilities.currentExtent.width != std::numeric_limits<uint32_t>::max()){
            return capabilities.currentExtent; // the gpu requires us to use exactly this resolution
        }
        else{
            int width, height; // the Gpu says pick whatever you want within these min/max limits
            glfwGetFramebufferSize(window, &width, &height); // get real pixel dimensions (handles HiDPI screens)

            VkExtent2D actualExtent = {
                static_cast<uint32_t>(width),
                static_cast<uint32_t>(height)
            };
            actualExtent.width = std::clamp(actualExtent.width, capabilities.minImageExtent.width, capabilities.maxImageExtent.width); // clamp width to allowed bounds
            actualExtent.height = std::clamp(actualExtent.height, capabilities.minImageExtent.height, capabilities.maxImageExtent.height); // clamp height to allowed bounds

            return actualExtent;
        }
    }

    bool isDeviceSuitable(VkPhysicalDevice device){
        QueueFamilyIndices indices = findQueueFamilies(device); // check graphics & present queue availability
        bool extensionsSupported = checkDeviceExtensionSupport(device); // check swapchain extension support
        bool swapChainAdequate = false;
        if(extensionsSupported){ // only query the swap chain if extensions exists
            SwapChainSupportDetails swapChainSupport = querySwapChainSupport(device);
            swapChainAdequate = !swapChainSupport.formats.empty() && !swapChainSupport.presentModes.empty(); // need at least one format & present mode
        }

        return indices.isComplete() && extensionsSupported && swapChainAdequate; // this because right now any gpu is fine
        //the tutorial was teaching the ways for gpu selection for AAA games which I commented out
    }

    void createLogicalDevice(){
        QueueFamilyIndices indices = findQueueFamilies(physicalDevice);
        /*VkDeviceQueueCreateInfo queueCreateInfo{};//Describe the number of queues we want
        queueCreateInfo.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
        queueCreateInfo.queueFamilyIndex = indices.graphicsFamily.value();
        queueCreateInfo.queueCount =1;*/

        std::set<uint32_t> uniqueQueueFamilies = {indices.graphicsFamily.value(), indices.presentFamily.value()}; // deduplicate if both are the same family
        std::vector<VkDeviceQueueCreateInfo> queueCreateInfos;

        float queuePriority = 1.0f; //assign priorities to the queues
        for (uint32_t queueFamily : uniqueQueueFamilies){
            VkDeviceQueueCreateInfo queueCreateInfo{};
            queueCreateInfo.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
            queueCreateInfo.queueFamilyIndex = queueFamily;
            queueCreateInfo.queueCount = 1; // 1 queue per family
            queueCreateInfo.pQueuePriorities = &queuePriority;

            queueCreateInfos.push_back(queueCreateInfo);
        }

        VkPhysicalDeviceFeatures deviceFeatures{}; // no optional GPU features enabled yet
        VkDeviceCreateInfo createInfo{};
        createInfo.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
        //createInfo.pQueueCreateInfos = &queueCreateInfo;
        //createInfo.queueCreateInfoCount =1;
        createInfo.pEnabledFeatures = &deviceFeatures;
        createInfo.queueCreateInfoCount = static_cast<uint32_t>(queueCreateInfos.size());
        createInfo.pQueueCreateInfos = queueCreateInfos.data();

        if (enableValidationLayers){
            createInfo.enabledLayerCount = static_cast<uint32_t>(validationLayers.size()); // legacy device validation layers
            createInfo.ppEnabledLayerNames = validationLayers.data();
        }
        else{
            createInfo.enabledLayerCount = 0; // fixed typo: was enabledExtensionCount = 0
        }
        createInfo.enabledExtensionCount = static_cast<uint32_t>(deviceExtensions.size()); // enable swapchain extension
        createInfo.ppEnabledExtensionNames = deviceExtensions.data();

        if (vkCreateDevice(physicalDevice, &createInfo, nullptr, &device) != VK_SUCCESS){
            throw std::runtime_error("failed to create logical device!");
        }
        vkGetDeviceQueue(device, indices.graphicsFamily.value(), 0, &graphicsQueue); // retrieve graphics queue handle
        vkGetDeviceQueue(device, indices.presentFamily.value(), 0, &presentQueue); // retrieve present queue handle
    }

    void createSwapChain(){
        SwapChainSupportDetails swapChainSupport = querySwapChainSupport(physicalDevice);

        VkSurfaceFormatKHR surfaceFormat = chooseSwapSurfaceFormat(swapChainSupport.formats); // choose color format
        VkPresentModeKHR presentMode = chooseSwapPresentMode(swapChainSupport.presentModes); // choose present mode
        VkExtent2D extent = chooseSwapExtent(swapChainSupport.capabilities); // choose resolution

        uint32_t imageCount = swapChainSupport.capabilities.minImageCount + 1; // how many images should we keep in swap chain
        if (swapChainSupport.capabilities.maxImageCount > 0 && imageCount > swapChainSupport.capabilities.maxImageCount){
            imageCount = swapChainSupport.capabilities.maxImageCount; // don't exceed GPU maximum
        }

        VkSwapchainCreateInfoKHR createInfo{};
        createInfo.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
        createInfo.surface = surface;

        createInfo.minImageCount = imageCount;
        createInfo.imageFormat = surfaceFormat.format;
        createInfo.imageColorSpace = surfaceFormat.colorSpace;
        createInfo.imageExtent = extent;
        createInfo.imageArrayLayers = 1; // 1 layer for standard 2D display (2 for VR stereo)
        createInfo.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT; //drawing directly to these images

        QueueFamilyIndices indices = findQueueFamilies(physicalDevice);
        uint32_t QueueFamilyIndices[] = {indices.graphicsFamily.value(), indices.presentFamily.value()};

        if (indices.graphicsFamily != indices.presentFamily){ //if both are different queues ,we need to share images between them
            createInfo.imageSharingMode = VK_SHARING_MODE_CONCURRENT;
            createInfo.queueFamilyIndexCount = 2;
            createInfo.pQueueFamilyIndices = QueueFamilyIndices;
        }
        else{
            createInfo.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE; // fastest mode when one queue does both
        }

        createInfo.preTransform = swapChainSupport.capabilities.currentTransform; //dont rotate the screen
        createInfo.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR; //ignore the alpha channels(no transparent)
        createInfo.presentMode = presentMode;
        createInfo.clipped = VK_TRUE; //Clip pixels that are hidden behind other windows
        createInfo.oldSwapchain = VK_NULL_HANDLE; // no previous swapchain passed here

        if (vkCreateSwapchainKHR(device, &createInfo, nullptr, &swapChain) != VK_SUCCESS){
            throw std::runtime_error("Failed to create Swap Chain");
        }

        vkGetSwapchainImagesKHR(device, swapChain, &imageCount, nullptr); //retieve the handles to the actual images craeted for us by vulkam
        swapChainImages.resize(imageCount);
        vkGetSwapchainImagesKHR(device, swapChain, &imageCount, swapChainImages.data());

        swapChainImageFormat = surfaceFormat.format; // save format for pipeline/renderpass
        swapChainExtent = extent; // save resolution for viewport/projection
    }

    VkImageView createImageView(VkImage image, VkFormat format, VkImageAspectFlags aspectFlags, uint32_t mipLevels){ // added a new parameter
        VkImageViewCreateInfo viewInfo{};
        viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        viewInfo.image = image;
        viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D; // standard 2D image
        viewInfo.format = format;

        //viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        viewInfo.subresourceRange.aspectMask = aspectFlags; // color or depth aspect
        viewInfo.subresourceRange.baseMipLevel = 0; // start at highest-res mip level
        viewInfo.subresourceRange.levelCount = mipLevels; // expose all mip levels
        viewInfo.subresourceRange.baseArrayLayer = 0;
        viewInfo.subresourceRange.layerCount = 1;

        VkImageView imageView;
        if (vkCreateImageView(device, &viewInfo, nullptr, &imageView) != VK_SUCCESS){
            throw std::runtime_error(" failed to create texture Image view");
        }
        return imageView;
    }

    void createImageViews(){
        swapChainImageViews.resize(swapChainImages.size());

        for (size_t i = 0; i < swapChainImages.size(); i++){
            /*VkImageViewCreateInfo createInfo{};
            createInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
            createInfo.image = swapChainImages[i];

            createInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;//tell Vulkan its a standard 2Dtexture and use our chosen color format
            createInfo.format = swapChainImageFormat;

            createInfo.components.r =VK_COMPONENT_SWIZZLE_IDENTITY;//Dont mix up the colors
            createInfo.components.g =VK_COMPONENT_SWIZZLE_IDENTITY;
            createInfo.components.b =VK_COMPONENT_SWIZZLE_IDENTITY;
            createInfo.components.a =VK_COMPONENT_SWIZZLE_IDENTITY;

            createInfo.subresourceRange.aspectMask= VK_IMAGE_ASPECT_COLOR_BIT;
            createInfo.subresourceRange.baseMipLevel=0;
            createInfo.subresourceRange.levelCount=1;
            createInfo.subresourceRange.baseArrayLayer=0;
            createInfo.subresourceRange.layerCount =1;


            if (vkCreateImageView(device, &createInfo ,nullptr, &swapChainImageViews[i]) != VK_SUCCESS){
                std::runtime_error("failed to create image views");
            }*/  // old loop

            swapChainImageViews[i] = createImageView(swapChainImages[i], swapChainImageFormat, VK_IMAGE_ASPECT_COLOR_BIT, 1); // reuse helper for each swapchain image
        }
    }

    void createDescriptorSetLayout(){
        VkDescriptorSetLayoutBinding uboLayoutBinding{};
        uboLayoutBinding.binding = 0; // matches layout(binding = 0) in shader.vert
        uboLayoutBinding.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        uboLayoutBinding.descriptorCount = 1;

        //only need this math in the vertex shader not the fragment shader
        uboLayoutBinding.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
        uboLayoutBinding.pImmutableSamplers = nullptr;

        // Sampler Binding
        VkDescriptorSetLayoutBinding samplerLayoutBinding{};
        samplerLayoutBinding.binding = 1; // matches layout(binding = 1) in shader.frag
        samplerLayoutBinding.descriptorCount = 1;
        samplerLayoutBinding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        samplerLayoutBinding.pImmutableSamplers = nullptr;
        // the texture is used in the fragment shader to color the pixels
        samplerLayoutBinding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

        std::array<VkDescriptorSetLayoutBinding, 2> bindings = {uboLayoutBinding, samplerLayoutBinding}; //bundle them together

        VkDescriptorSetLayoutCreateInfo layoutInfo{};
        layoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        layoutInfo.bindingCount = static_cast<uint32_t>(bindings.size());
        layoutInfo.pBindings = bindings.data();

        if (vkCreateDescriptorSetLayout(device, &layoutInfo, nullptr, &descriptorSetLayout) != VK_SUCCESS){
            throw std::runtime_error("failed to create descriptor set layout !");
        }
    }

    void createRenderPass(){
        // 1) the color attachment
        VkAttachmentDescription colorAttachment{}; //whiteboard manager
        colorAttachment.format = swapChainImageFormat;
        colorAttachment.samples = msaaSamples; //msaa
        colorAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; //wipe it clean before drawing
        colorAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE; //save it in memory
        colorAttachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        colorAttachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        colorAttachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        colorAttachment.finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL; //new (MSAA images can't be presented directly)

        //The subpass reference( tells the pipeline where to find the whigteboard)
        VkAttachmentReference colorAttachmentRef{};
        colorAttachmentRef.attachment = 0; //the index of the attachment array
        colorAttachmentRef.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

        // 2 The Depth attachment
        VkAttachmentDescription depthAttachment{};
        depthAttachment.format = findDepthFormat();
        depthAttachment.samples = msaaSamples; //msaa
        depthAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; // reset depth to 1.0 before drawing
        depthAttachment.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE; // we dont need to save the depth data after drawing
        depthAttachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        depthAttachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        depthAttachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        depthAttachment.finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

        VkAttachmentReference depthAttachmentRef{};
        depthAttachmentRef.attachment = 1; // index 1 in attachments array
        depthAttachmentRef.layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

        //The resolve attachment - Actual Swap chain image
        VkAttachmentDescription colorAttachmentResolve{};
        colorAttachmentResolve.format = swapChainImageFormat;
        colorAttachmentResolve.samples = VK_SAMPLE_COUNT_1_BIT; // single-sample image that can be shown on monitor
        colorAttachmentResolve.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE; // gets overwritten by MSAA resolve anyway
        colorAttachmentResolve.storeOp = VK_ATTACHMENT_STORE_OP_STORE; // store resolved pixels for presentation
        colorAttachmentResolve.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        colorAttachmentResolve.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        colorAttachmentResolve.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        colorAttachmentResolve.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR; // transition directly to presentable layout

        VkAttachmentReference colorAttachmentResolveRef{};
        colorAttachmentResolveRef.attachment = 2; // index 2 in attachments array
        colorAttachmentResolveRef.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

        // 3) The Subpass (A render pass can have multiple steps; we just need one)
        VkSubpassDescription subpass{};
        subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        subpass.colorAttachmentCount = 1;
        subpass.pColorAttachments = &colorAttachmentRef; // draw into MSAA color buffer
        subpass.pDepthStencilAttachment = &depthAttachmentRef; // tells to subpass depth reference
        subpass.pResolveAttachments = &colorAttachmentResolveRef; // automatically downsample MSAA -> swapchain image

        // 4) Subpass Dependancy
        VkSubpassDependency dependency{};
        dependency.srcSubpass = VK_SUBPASS_EXTERNAL; // implicit commands before this render pass
        dependency.dstSubpass = 0; // our subpass 0
        dependency.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT; // wait for image acquire & previous depth tests
        dependency.srcAccessMask = 0;
        dependency.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
        dependency.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT; // allow color & depth writes after wait

        // Bundle them up and create
        std::array<VkAttachmentDescription, 3> attachments = {colorAttachment, depthAttachment, colorAttachmentResolve}; // changed to 3
        VkRenderPassCreateInfo renderPassInfo{};
        renderPassInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
        renderPassInfo.attachmentCount = static_cast<uint32_t>(attachments.size());
        renderPassInfo.pAttachments = attachments.data();
        renderPassInfo.subpassCount = 1;
        renderPassInfo.pSubpasses = &subpass;
        renderPassInfo.dependencyCount = 1;
        renderPassInfo.pDependencies = &dependency;

        if (vkCreateRenderPass(device, &renderPassInfo, nullptr, &renderPass) != VK_SUCCESS){
            throw std::runtime_error("failed to create render pass!");
        }
    }

    void createGraphicsPipeline(){
        auto vertshaderCode = readFile(std::string(VULKAN_ENGINE_SHADER_DIR) + "/vert.spv"); // load compiled vertex shader
        auto fragshaderCode = readFile(std::string(VULKAN_ENGINE_SHADER_DIR) + "/frag.spv"); // load compiled fragment shader

        VkShaderModule vertShaderModule = createShaderModule(vertshaderCode); // wrap vertex SPIR-V
        VkShaderModule fragShaderModule = createShaderModule(fragshaderCode); // wrap fragment SPIR-V

        VkPipelineShaderStageCreateInfo vertShaderStageInfo{}; // configure the vertex shader stage
        vertShaderStageInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        vertShaderStageInfo.stage = VK_SHADER_STAGE_VERTEX_BIT;
        vertShaderStageInfo.module = vertShaderModule;
        vertShaderStageInfo.pName = "main"; // tell Vulkan which function to run inside the shader

        VkPipelineShaderStageCreateInfo fragShaderStageInfo{}; // configure the fragment shader stage
        fragShaderStageInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        fragShaderStageInfo.stage = VK_SHADER_STAGE_FRAGMENT_BIT;
        fragShaderStageInfo.module = fragShaderModule;
        fragShaderStageInfo.pName = "main";

        VkPipelineShaderStageCreateInfo shaderStages[] = {vertShaderStageInfo, fragShaderStageInfo};

        std::vector<VkDynamicState> dynamicStates = { //Dynamic state (lets us resize window without rebuilding pipeline)
            VK_DYNAMIC_STATE_VIEWPORT,
            VK_DYNAMIC_STATE_SCISSOR
        };

        VkPipelineDynamicStateCreateInfo dynamicState{};
        dynamicState.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
        dynamicState.dynamicStateCount = static_cast<uint32_t>(dynamicStates.size());
        dynamicState.pDynamicStates = dynamicStates.data();

        //Vertex input
        auto bindingDescription = Vertex::getBindingDescription();
        auto attributeDescriptions = Vertex::getAttributeDescription();

        VkPipelineVertexInputStateCreateInfo vertexInputInfo{};
        vertexInputInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
        vertexInputInfo.vertexBindingDescriptionCount = 1;
        vertexInputInfo.pVertexBindingDescriptions = &bindingDescription;
        vertexInputInfo.vertexAttributeDescriptionCount = static_cast<uint32_t>(attributeDescriptions.size());
        vertexInputInfo.pVertexAttributeDescriptions = attributeDescriptions.data();

        //Input assembly (tell vulkan we are drawing triangles)
        VkPipelineInputAssemblyStateCreateInfo inputAssembly{};
        inputAssembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
        inputAssembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST; // every 3 vertices = 1 independent triangle
        inputAssembly.primitiveRestartEnable = VK_FALSE;

        //ViewPort and Scissor
        VkViewport viewport{};
        viewport.x = 0.0f;
        viewport.y = 0.0f;
        viewport.width = (float) swapChainExtent.width;
        viewport.height = (float) swapChainExtent.height;
        viewport.minDepth = 0.0f;
        viewport.maxDepth = 1.0f;

        VkRect2D scissor{};
        scissor.offset = {0, 0};
        scissor.extent = swapChainExtent;

        VkPipelineViewportStateCreateInfo viewportState{};
        viewportState.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
        viewportState.viewportCount = 1;
        viewportState.pViewports = &viewport; // ignored when dynamic viewport is enabled, set per-frame in recordCommandBuffer
        viewportState.scissorCount = 1;
        viewportState.pScissors = &scissor; // ignored when dynamic scissor is enabled

        //Rasterizer(turns geometry into physical pixels)
        VkPipelineRasterizationStateCreateInfo rasterizer{};
        rasterizer.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
        rasterizer.depthClampEnable = VK_FALSE;
        rasterizer.rasterizerDiscardEnable = VK_FALSE;
        rasterizer.polygonMode = VK_POLYGON_MODE_FILL; //draw solid triangles
        rasterizer.lineWidth = 1.0f;
        rasterizer.cullMode = VK_CULL_MODE_NONE; //hides the back of the triangle (NONE renders both sides so nothing vanishes)
        rasterizer.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE; // standard CCW winding order (matches glTF)
        rasterizer.depthBiasEnable = VK_FALSE;

        //Multisampling (Anti-Aliasing - smoothing out jagged edges)
        VkPipelineMultisampleStateCreateInfo multisampling{};
        multisampling.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
        multisampling.sampleShadingEnable = VK_FALSE;
        multisampling.rasterizationSamples = msaaSamples; //updated

        //Color blending
        VkPipelineColorBlendAttachmentState colorBlendAttachment{};
        colorBlendAttachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
        colorBlendAttachment.blendEnable = VK_FALSE; //no transparency yet

        VkPipelineColorBlendStateCreateInfo colorBlending{};
        colorBlending.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
        colorBlending.logicOpEnable = VK_FALSE;
        colorBlending.attachmentCount = 1;
        colorBlending.pAttachments = &colorBlendAttachment;

        //Depth testing state
        VkPipelineDepthStencilStateCreateInfo depthStencil{};
        depthStencil.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
        depthStencil.depthTestEnable = VK_TRUE; // discard fragments hidden behind closer ones
        depthStencil.depthWriteEnable = VK_TRUE; // allow the pipeline to write to the depth buffer
        depthStencil.depthCompareOp = VK_COMPARE_OP_LESS; //"lower" depth means "closer to camera"
        depthStencil.depthBoundsTestEnable = VK_FALSE;
        depthStencil.stencilTestEnable = VK_FALSE;

        //Pipeline Layout (for passing global variable to the shaders later)
        VkPipelineLayoutCreateInfo pipelineLayoutInfo{};
        pipelineLayoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        pipelineLayoutInfo.setLayoutCount = 1; //changed to 1 after the descriptor set layout function
        pipelineLayoutInfo.pSetLayouts = &descriptorSetLayout;
        pipelineLayoutInfo.pushConstantRangeCount = 0;
        pipelineLayoutInfo.pPushConstantRanges = nullptr;

        if (vkCreatePipelineLayout(device, &pipelineLayoutInfo, nullptr, &pipelineLayout) != VK_SUCCESS){
            throw std::runtime_error("failed to create pipeline layout!");
        }

        VkGraphicsPipelineCreateInfo pipelineInfo{};
        pipelineInfo.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;

        //Programmable Shaders
        pipelineInfo.stageCount = 2;
        pipelineInfo.pStages = shaderStages;

        // fixed function States
        pipelineInfo.pVertexInputState = &vertexInputInfo;
        pipelineInfo.pInputAssemblyState = &inputAssembly;
        pipelineInfo.pViewportState = &viewportState;
        pipelineInfo.pRasterizationState = &rasterizer;
        pipelineInfo.pMultisampleState = &multisampling;
        //pipelineInfo.pDepthStencilState = nullptr;
        pipelineInfo.pDepthStencilState = &depthStencil;
        pipelineInfo.pColorBlendState = &colorBlending;
        pipelineInfo.pDynamicState = &dynamicState;

        //pipeline layout
        pipelineInfo.layout = pipelineLayout;

        // render pass
        pipelineInfo.renderPass = renderPass;
        pipelineInfo.subpass = 0; //the index of subpass we created

        //optimization
        pipelineInfo.basePipelineHandle = VK_NULL_HANDLE;
        pipelineInfo.basePipelineIndex = -1;

        if (vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &pipelineInfo, nullptr, &graphicsPipeline) != VK_SUCCESS){
            throw std::runtime_error("failed to create graphics pipeline!");
        }

        // Shader modules are only needed during pipeline compilation, so destroy them right away
        vkDestroyShaderModule(device, fragShaderModule, nullptr);
        vkDestroyShaderModule(device, vertShaderModule, nullptr);
    }

    void createFramebuffers(){
        swapChainFramebuffers.resize(swapChainImageViews.size());

        for (size_t i = 0; i < swapChainImageViews.size(); i++){
            /* VkImageView attachments[]={
                swapChainImageViews[i]
            };*/

            // New array of 3 attachments (MSAA color, MSAA depth, and single-sample swapchain resolve target)
            std::array<VkImageView, 3> attachments = {
                colorImageView, // MSAA color target
                depthImageView, //Depth (same depth buffer used for every frame )
                swapChainImageViews[i] //color (resolve target presented to screen)
            };

            VkFramebufferCreateInfo framebufferInfo{};
            framebufferInfo.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
            framebufferInfo.renderPass = renderPass; // tell it which manager to use
            framebufferInfo.attachmentCount = static_cast<uint32_t>(attachments.size());
            framebufferInfo.pAttachments = attachments.data(); //Plug in the image view
            framebufferInfo.width = swapChainExtent.width;
            framebufferInfo.height = swapChainExtent.height;
            framebufferInfo.layers = 1;

            if (vkCreateFramebuffer(device, &framebufferInfo, nullptr, &swapChainFramebuffers[i]) != VK_SUCCESS){
                throw std::runtime_error("failed to create framebuffer!");
            }
        }
    }

    // Finds a GPU memory heap index that matches both the buffer's typeFilter and our desired properties (e.g. CPU-visible or GPU-local)
    uint32_t findMemoryType(uint32_t typeFilter, VkMemoryPropertyFlags properties){
        VkPhysicalDeviceMemoryProperties memProperties;
        vkGetPhysicalDeviceMemoryProperties(physicalDevice, &memProperties); // query GPU memory heaps

        for (uint32_t i = 0; i < memProperties.memoryTypeCount; i++){
            if((typeFilter & (1 << i)) && (memProperties.memoryTypes[i].propertyFlags & properties) == properties){
                return i; // found matching memory type
            }
        }
        throw std::runtime_error("failed to find suitable memory type ");
    }

    // helper function 1 : builds any kind of buffer we ask for
    void createBuffer(VkDeviceSize size, VkBufferUsageFlags usage, VkMemoryPropertyFlags properties, VkBuffer& buffer, VkDeviceMemory& bufferMemory){
        VkBufferCreateInfo bufferInfo{};
        bufferInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        bufferInfo.size = size; // byte size of buffer
        bufferInfo.usage = usage; // how buffer will be used (vertex, index, staging, uniform, etc.)
        bufferInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE; // used by one queue family at a time

        if (vkCreateBuffer(device, &bufferInfo, nullptr, &buffer) != VK_SUCCESS){
            throw std::runtime_error("failed to create buffer!");
        }

        VkMemoryRequirements memRequirements;
        vkGetBufferMemoryRequirements(device, buffer, &memRequirements); // ask GPU how much memory & alignment it needs

        VkMemoryAllocateInfo allocInfo{};
        allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        allocInfo.allocationSize = memRequirements.size;
        allocInfo.memoryTypeIndex = findMemoryType(memRequirements.memoryTypeBits, properties);

        if (vkAllocateMemory(device, &allocInfo, nullptr, &bufferMemory) != VK_SUCCESS){
            throw std::runtime_error("failed to allocate Buffer memory");
        }
        vkBindBufferMemory(device, buffer, bufferMemory, 0); // attach allocated memory to the buffer
    }

    // Allocates and starts recording a temporary one-shot command buffer (used for copies & layout transitions)
    VkCommandBuffer beginSingleTimeCommands(){
        VkCommandBufferAllocateInfo allocInfo{};
        allocInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        allocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        allocInfo.commandPool = commandPool;
        allocInfo.commandBufferCount = 1;

        VkCommandBuffer commandBuffer;
        vkAllocateCommandBuffers(device, &allocInfo, &commandBuffer);

        VkCommandBufferBeginInfo beginInfo{};
        beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;

        //this flag tellls vulkan we are only using this buffer once and then destroying it
        beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;

        vkBeginCommandBuffer(commandBuffer, &beginInfo); // start recording
        return commandBuffer;
    }

    // Finishes, submits, waits for, and frees a one-shot command buffer
    void endsingleTimeCommands(VkCommandBuffer commandBuffer){
        //stop recording
        vkEndCommandBuffer(commandBuffer);

        //Preparing to send it to the gpu
        VkSubmitInfo submitInfo{};
        submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        submitInfo.commandBufferCount = 1;
        submitInfo.pCommandBuffers = &commandBuffer;

        //send
        vkQueueSubmit(graphicsQueue, 1, &submitInfo, VK_NULL_HANDLE);

        // wait for gpu to finish
        vkQueueWaitIdle(graphicsQueue);

        //clean up the temporary command bufffer (so memory doesn't leak)
        vkFreeCommandBuffers(device, commandPool, 1, &commandBuffer);
    }

    //Helper function 2 : Instructs GPU to copy data from one buffer to other
    void copyBuffer(VkBuffer srcBuffer, VkBuffer dstBuffer, VkDeviceSize size){
        VkCommandBufferAllocateInfo allocInfo{};
        allocInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        allocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        allocInfo.commandPool = commandPool;
        allocInfo.commandBufferCount = 1;

        VkCommandBuffer commandBuffer;
        vkAllocateCommandBuffers(device, &allocInfo, &commandBuffer); // allocate temporary copy command buffer

        VkCommandBufferBeginInfo beginInfo{};
        beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;

        vkBeginCommandBuffer(commandBuffer, &beginInfo); // start recording copy

        VkBufferCopy copyRegion{};
        copyRegion.size = size; // copy full byte length from offset 0 to 0
        vkCmdCopyBuffer(commandBuffer, srcBuffer, dstBuffer, 1, &copyRegion); // GPU DMA copy command

        vkEndCommandBuffer(commandBuffer); // stop recording

        VkSubmitInfo submitInfo{};
        submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        submitInfo.commandBufferCount = 1;
        submitInfo.pCommandBuffers = &commandBuffer;

        vkQueueSubmit(graphicsQueue, 1, &submitInfo, VK_NULL_HANDLE); // submit copy
        vkQueueWaitIdle(graphicsQueue); // wait until copy completes

        vkFreeCommandBuffers(device, commandPool, 1, &commandBuffer); // free temporary buffer
    }

    // Helper function: creates any 2D VkImage (textures, depth buffer, MSAA color target) and allocates its GPU memory
    void createImage(uint32_t width, uint32_t height, uint32_t mipLevels, VkSampleCountFlagBits numSamples, VkFormat format, VkImageTiling tiling, VkImageUsageFlags usage, VkMemoryPropertyFlags properties, VkImage& image, VkDeviceMemory& imageMemory){ // added new parameter
        VkImageCreateInfo imageInfo{};
        imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        imageInfo.imageType = VK_IMAGE_TYPE_2D;
        imageInfo.extent.width = width;
        imageInfo.extent.height = height;
        imageInfo.extent.depth = 1; // 2D images always have depth = 1
        imageInfo.mipLevels = mipLevels;
        // imageInfo.mipLevels = 1;
        imageInfo.arrayLayers = 1;
        imageInfo.format = format;
        imageInfo.tiling = tiling; // OPTIMAL lets GPU arrange texels for fast sampling
        imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED; // contents start undefined
        imageInfo.usage = usage;
        imageInfo.samples = numSamples; //updated
        imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

        if (vkCreateImage(device, &imageInfo, nullptr, &image) != VK_SUCCESS){
            throw std::runtime_error("failed to create an Image ");
        }

        VkMemoryRequirements memRequirements;
        vkGetImageMemoryRequirements(device, image, &memRequirements); // query byte size & memory type bits

        VkMemoryAllocateInfo allocInfo{};
        allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        allocInfo.allocationSize = memRequirements.size;
        allocInfo.memoryTypeIndex = findMemoryType(memRequirements.memoryTypeBits, properties);

        if (vkAllocateMemory(device, &allocInfo, nullptr, &imageMemory) != VK_SUCCESS){
            throw std::runtime_error("failed to allocate Image memory");
        }
        vkBindImageMemory(device, image, imageMemory, 0); // bind memory to the image
    }

    // Inserts a pipeline barrier to safely change an image's memory layout (e.g. UNDEFINED -> TRANSFER_DST)
    void transitionImageLayout(VkImage image, VkFormat format, VkImageLayout oldLayout, VkImageLayout newLayout, uint32_t mipLevels){
        VkCommandBuffer commandBuffer = beginSingleTimeCommands();
        VkImageMemoryBarrier barrier{};
        barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        barrier.oldLayout = oldLayout;
        barrier.newLayout = newLayout;
        barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED; // not transferring queue ownership
        barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.image = image;

        barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        barrier.subresourceRange.baseMipLevel = 0;
        barrier.subresourceRange.levelCount = mipLevels; // transition all mip levels together
        barrier.subresourceRange.baseArrayLayer = 0;
        barrier.subresourceRange.layerCount = 1;

        VkPipelineStageFlags sourceStage;
        VkPipelineStageFlags destinationStage;

        if (oldLayout == VK_IMAGE_LAYOUT_UNDEFINED && newLayout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL){
            barrier.srcAccessMask = 0; // nothing needs to finish beforehand
            barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT; // transfer writes must wait on this transition

            sourceStage = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
            destinationStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
        }
        else if (oldLayout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL && newLayout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL){
            barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT; // transfer writes must finish first
            barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT; // fragment shader reads wait until done

            sourceStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
            destinationStage = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        }
        else{
            throw std::invalid_argument("Unsopported layout transitions");
        }

        vkCmdPipelineBarrier(
            commandBuffer,
            sourceStage, destinationStage,
            0,
            0, nullptr,
            0, nullptr,
            1, &barrier
        );

        endsingleTimeCommands(commandBuffer);
    }

    // Copies raw RGBA pixel bytes from a staging buffer into mip level 0 of a VkImage
    void copyBufferToImage(VkBuffer buffer, VkImage image, uint32_t width, uint32_t height){
        VkCommandBuffer commandBuffer = beginSingleTimeCommands();
        VkBufferImageCopy region{};
        region.bufferOffset = 0; // start at byte 0 of staging buffer
        region.bufferRowLength = 0; // tightly packed rows
        region.bufferImageHeight = 0; // tightly packed height

        region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        region.imageSubresource.mipLevel = 0; // copy into base full-resolution level
        region.imageSubresource.baseArrayLayer = 0;
        region.imageSubresource.layerCount = 1;

        region.imageOffset = {0, 0, 0};
        region.imageExtent = {width, height, 1};

        vkCmdCopyBufferToImage(
            commandBuffer,
            buffer,
            image,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            1,
            &region
        );
        endsingleTimeCommands(commandBuffer);
    }

    // Generates progressively halved mipmap levels on the GPU using vkCmdBlitImage
    void generateMipmaps(VkImage image, VkFormat imageFormat, int32_t texWidth, int32_t texHeight, uint32_t mipLevels){
        VkFormatProperties formatProperties;
        vkGetPhysicalDeviceFormatProperties(physicalDevice, imageFormat, &formatProperties);
        if(!(formatProperties.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT)){
            throw std::runtime_error("Texture Image format does not support linear blitting");
        }

        VkCommandBuffer commandBuffer = beginSingleTimeCommands();
        VkImageMemoryBarrier barrier{};
        barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        barrier.image = image;
        barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        barrier.subresourceRange.baseArrayLayer = 0;
        barrier.subresourceRange.layerCount = 1;
        barrier.subresourceRange.levelCount = 1; // transition 1 mip level at a time

        int32_t mipWidth = texWidth;
        int32_t mipHeight = texHeight;

        for (uint32_t i = 1; i < mipLevels; i++){
            // Transition previous mip level (i - 1) from TRANSFER_DST to TRANSFER_SRC so we can read from it
            barrier.subresourceRange.baseMipLevel = i - 1;
            barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;

            vkCmdPipelineBarrier(commandBuffer, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);

            VkImageBlit blit{};
            blit.srcOffsets[0] = {0, 0, 0};
            blit.srcOffsets[1] = {mipWidth, mipHeight, 1}; // full area of level i - 1
            blit.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            blit.srcSubresource.mipLevel = i - 1;
            blit.srcSubresource.baseArrayLayer = 0;
            blit.srcSubresource.layerCount = 1;
            blit.dstOffsets[0] = {0, 0, 0};
            blit.dstOffsets[1] = {mipWidth > 1 ? mipWidth / 2 : 1, mipHeight > 1 ? mipHeight / 2 : 1, 1}; // half size (never 0) for level i
            blit.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            blit.dstSubresource.mipLevel = i;
            blit.dstSubresource.baseArrayLayer = 0;
            blit.dstSubresource.layerCount = 1;

            //Command to shrink the image
            vkCmdBlitImage(commandBuffer, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_LINEAR);

            // Level i - 1 is done being copied from; transition it to SHADER_READ_ONLY_OPTIMAL
            barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            barrier.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
            barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;

            vkCmdPipelineBarrier(commandBuffer, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);

            if (mipWidth > 1) mipWidth /= 2; // shrink width for next iteration
            if (mipHeight > 1) mipHeight /= 2; // shrink height for next iteration
        }

        // Transition the final (smallest 1x1) mip level to SHADER_READ_ONLY_OPTIMAL
        barrier.subresourceRange.baseMipLevel = mipLevels - 1;
        barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;

        vkCmdPipelineBarrier(commandBuffer, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);

        endsingleTimeCommands(commandBuffer);
    }

    // Loads a .gltf or .glb model using fastgltf and walks its scene graph to collect all meshes
    void loadModel() {
        // Build the full path to the model using our CMake resource directory macro
        std::filesystem::path path =
            std::filesystem::path(VULKAN_ENGINE_RESOURCE_DIR) / "objects" / "grim reaper.glb";

        // Read the file bytes from disk into fastgltf's buffer
        auto data = fastgltf::GltfDataBuffer::FromPath(path);
        if (data.error() != fastgltf::Error::None) {
            throw std::runtime_error(
                "Failed to open glTF file (" + path.string() + "): " +
                std::string(fastgltf::getErrorMessage(data.error()))
            );
        }

        // Tell fastgltf to automatically load any external .bin geometry files or external texture files
        constexpr auto gltfOptions =
            fastgltf::Options::LoadExternalBuffers |
            fastgltf::Options::LoadExternalImages;

        // Enable common glTF extensions so models using them don't get rejected
        constexpr auto supportedExtensions =
            fastgltf::Extensions::KHR_mesh_quantization |
            fastgltf::Extensions::KHR_texture_transform;

        fastgltf::Parser parser(supportedExtensions); // create the fastgltf parser
        // Parse the .gltf or .glb (auto-detects binary vs ASCII) and print the exact error if it fails
        auto assetExpected = parser.loadGltf(data.get(), path.parent_path(), gltfOptions);
        if (assetExpected.error() != fastgltf::Error::None) {
            throw std::runtime_error(
                std::string("Failed to parse glTF file: ") +
                std::string(fastgltf::getErrorName(assetExpected.error())) + " - " +
                std::string(fastgltf::getErrorMessage(assetExpected.error()))
            );
        }

        // Move the parsed asset into our class member so createTextureImage() can read its textures later
        gltfAsset = std::move(assetExpected.get());

        // Pick the default scene (or scene 0 if none is specified)
        std::size_t sceneIndex = gltfAsset.defaultScene.value_or(0);
        // Walk every node in the scene tree, automatically multiplying parent * child transform matrices
        fastgltf::iterateSceneNodes(
            gltfAsset,
            sceneIndex,
            fastgltf::math::fmat4x4(), // start at root with identity matrix
            [&](fastgltf::Node& node, fastgltf::math::fmat4x4 matrix) {
                if (node.meshIndex.has_value()) { // if this node actually has a mesh attached
                    glm::mat4 worldTransform = glm::make_mat4(matrix.data()); // convert fastgltf 4x4 matrix into glm::mat4
                    loadMesh(gltfAsset.meshes[*node.meshIndex], worldTransform); // extract its vertices & indices
                }
            }
        );

        // Catch empty scenes early before trying to create a 0-byte Vulkan buffer
        if (vertices.empty() || indices.empty()) {
            throw std::runtime_error("glTF file contained no renderable geometry!");
        }
    }

    // Extracts POSITION, TEXCOORD_0, and indices from every primitive inside a glTF mesh
    void loadMesh(const fastgltf::Mesh& mesh, const glm::mat4& transform) {
        for (const fastgltf::Primitive& primitive : mesh.primitives) {
            auto posIt = primitive.findAttribute("POSITION"); // look for vertex positions
            if (posIt == primitive.attributes.end()) continue; // skip primitives with no position data

            uint32_t vertexStart = static_cast<uint32_t>(vertices.size()); // remember where this primitive's vertices begin so indices stay aligned

            // 1. Positions
            const fastgltf::Accessor& posAcc = gltfAsset.accessors[posIt->accessorIndex]; // get position accessor metadata
            vertices.resize(vertexStart + posAcc.count); // pre-allocate space for this primitive's vertices

            // Iterate every 3D position in the accessor and bake the node's world transform into it
            fastgltf::iterateAccessorWithIndex<glm::vec3>(
                gltfAsset, posAcc, [&](glm::vec3 pos, std::size_t idx) {
                    Vertex v{};
                    v.pos = glm::vec3(transform * glm::vec4(pos, 1.0f)); // transform local vertex into world space
                    v.color = {1.0f, 1.0f, 1.0f}; // default white color (multiplied with texture in shader)
                    v.texCoord = {0.0f, 0.0f}; // default UV if mesh doesn't have TEXCOORD_0
                    vertices[vertexStart + idx] = v;
                }
            );

            // 2. Optional UVs (note: glTF already uses Vulkan's top-left UV origin, so NO Y-flip needed!)
            auto uvIt = primitive.findAttribute("TEXCOORD_0");
            if (uvIt != primitive.attributes.end()) {
                const fastgltf::Accessor& uvAcc = gltfAsset.accessors[uvIt->accessorIndex];
                fastgltf::iterateAccessorWithIndex<glm::vec2>(
                    gltfAsset, uvAcc, [&](glm::vec2 uv, std::size_t idx) {
                        vertices[vertexStart + idx].texCoord = uv; // write UV directly into the matching vertex
                    }
                );
            }

            // 3. Indices (or sequential fallback for non-indexed primitives)
            if (primitive.indicesAccessor.has_value()) {
                const fastgltf::Accessor& idxAcc = gltfAsset.accessors[*primitive.indicesAccessor];
                indices.reserve(indices.size() + idxAcc.count); // avoid repeated reallocations
                // fastgltf automatically widens uint8/uint16 indices into uint32_t for us
                fastgltf::iterateAccessor<std::uint32_t>(
                    gltfAsset, idxAcc, [&](std::uint32_t idx) {
                        indices.push_back(vertexStart + idx); // offset by vertexStart so multi-mesh models index correctly
                    }
                );
            } else {
                // Non-indexed primitive: just emit 0, 1, 2, ... offset by vertexStart
                indices.reserve(indices.size() + posAcc.count);
                for (std::size_t i = 0; i < posAcc.count; ++i) {
                    indices.push_back(vertexStart + static_cast<uint32_t>(i));
                }
            }
        }
    }

    void createVertexBuffer(){
        VkDeviceSize bufferSize = sizeof(vertices[0]) * vertices.size(); // total byte size of vertex array

        /*VkBufferCreateInfo bufferInfo{};
        bufferInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        bufferInfo.size = bufferSize;
        bufferInfo.usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
        bufferInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

        if (vkCreateBuffer(device, &bufferInfo ,nullptr ,&vertexBuffer )!= VK_SUCCESS){
            throw std::runtime_error("failed to create vertex buffer");

        }
        VkMemoryRequirements memRequirements;
        vkGetBufferMemoryRequirements(device , vertexBuffer , &memRequirements);

        VkMemoryAllocateInfo allocInfo{};
        allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        allocInfo.allocationSize = memRequirements.size;
        allocInfo.memoryTypeIndex = findMemoryType(memRequirements.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);

        if(vkAllocateMemory(device, &allocInfo, nullptr , &vertexBufferMemory)!= VK_SUCCESS){
            throw std::runtime_error("failed to allocate vertex buffer memory");

        }

        vkBindBufferMemory (device, vertexBuffer, vertexBufferMemory, 0);

        void* data;
        vkMapMemory(device , vertexBufferMemory , 0, bufferSize , 0,&data);
          memcpy(data, vertices.data(),(size_t)bufferSize);
        vkUnmapMemory(device,vertexBufferMemory);  */

        // now we have other tools so we dont need this

        VkBuffer stagingBuffer;
        VkDeviceMemory stagingBufferMemory;

        //slow staging buffer that cpu can write to
        createBuffer(bufferSize, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, stagingBuffer, stagingBufferMemory);

        // map and copy our array into staging buffer
        void* data;
        vkMapMemory(device, stagingBufferMemory, 0, bufferSize, 0, &data);
        memcpy(data, vertices.data(), (size_t)bufferSize);
        vkUnmapMemory(device, stagingBufferMemory);

        //gpu only memory buffer
        createBuffer(bufferSize, VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, vertexBuffer, vertexBufferMemory);

        // command gpu to copy from staging to fast memory
        copyBuffer(stagingBuffer, vertexBuffer, bufferSize);

        // Destroy the temporary staging buffer
        vkDestroyBuffer(device, stagingBuffer, nullptr);
        vkFreeMemory(device, stagingBufferMemory, nullptr);
    }

    void createIndexBuffer(){
        VkDeviceSize bufferSize = sizeof(indices[0]) * indices.size(); // total byte size of index array

        VkBuffer stagingBuffer;
        VkDeviceMemory stagingBufferMemory;
        // CPU-writable staging buffer
        createBuffer(bufferSize, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, stagingBuffer, stagingBufferMemory);

        // Copy indices into staging buffer
        void* data;
        vkMapMemory(device, stagingBufferMemory, 0, bufferSize, 0, &data);
        memcpy(data, indices.data(), (size_t)bufferSize);
        vkUnmapMemory(device, stagingBufferMemory);

        // Fast GPU-only index buffer
        createBuffer(bufferSize, VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, indexBuffer, indexBufferMemory);

        // Transfer staging -> GPU-local index buffer
        copyBuffer(stagingBuffer, indexBuffer, bufferSize);

        // Free temporary staging buffer
        vkDestroyBuffer(device, stagingBuffer, nullptr);
        vkFreeMemory(device, stagingBufferMemory, nullptr);
    }

    void createUniformBuffers(){
        VkDeviceSize bufferSize = sizeof(UniformBufferObject);

        uniformBuffers.resize(swapChainImages.size()); // one uniform buffer per swapchain image
        uniformBuffersMemory.resize(swapChainImages.size());
        uniformBuffersMapped.resize(swapChainImages.size());

        for (size_t i = 0; i < swapChainImages.size(); i++){
            createBuffer(bufferSize, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, uniformBuffers[i], uniformBuffersMemory[i]);
            vkMapMemory(device, uniformBuffersMemory[i], 0, bufferSize, 0, &uniformBuffersMapped[i]); // keep permanently mapped so we can memcpy every frame
        }
    }

    void createTextureImage(){
        /*
        int texWidth , texHeight , texChannels;

        // tell stb_image to read the file and force it to have an alpha channel
        stbi_uc* pixels = stbi_load((std::string(VULKAN_ENGINE_RESOURCE_DIR) + "/textures/viking_room.png").c_str(), &texWidth, &texHeight, &texChannels,STBI_rgb_alpha);

        //calculate the total size of image in bytes ( width * height x4 bytes)

        VkDeviceSize imageSize = texWidth * texHeight * 4;

        mipLevels = static_cast<uint32_t>(std::floor(std::log2(std:: max(texWidth, texHeight))))+1;

        if(!pixels){
            throw std::runtime_error("failed to load texture image");

        }

        // create temporary staging buffer

        VkBuffer stagingBuffer;
        VkDeviceMemory stagingBufferMemory;
        createBuffer(imageSize , VK_BUFFER_USAGE_TRANSFER_SRC_BIT ,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |VK_MEMORY_PROPERTY_HOST_COHERENT_BIT , stagingBuffer , stagingBufferMemory);

        //map memory and copy pixels into the staging buffer

        void* data;
         vkMapMemory(device , stagingBufferMemory , 0 , imageSize , 0 , &data);
         memcpy(data , pixels , static_cast<size_t>(imageSize));
         vkUnmapMemory(device , stagingBufferMemory);

        // clean the original pixel array
        stbi_image_free(pixels);
        */

        int texWidth = 1, texHeight = 1, texChannels = 4; // default 1x1 dimensions in case model has no texture
        stbi_uc* decodedPixels = nullptr; // will hold RGBA bytes decoded by stb_image

        // Small helper lambda to decode compressed PNG/JPEG bytes from memory into 4-channel RGBA
        auto decodeBytes = [&](const std::byte* bytes, std::size_t byteCount) {
            decodedPixels = stbi_load_from_memory(
                reinterpret_cast<const stbi_uc*>(bytes), // pointer to compressed PNG/JPEG bytes
                static_cast<int>(byteCount), // byte length of the compressed image
                &texWidth, &texHeight, &texChannels, STBI_rgb_alpha // force 4-channel RGBA output
            );
        };

        // Pick the first material's baseColorTexture, or fall back to images[0]
        std::optional<std::size_t> imageIndex;
        if (!gltfAsset.materials.empty() &&
            gltfAsset.materials[0].pbrData.baseColorTexture.has_value()) {
            std::size_t texIdx = gltfAsset.materials[0].pbrData.baseColorTexture->textureIndex; // index into gltfAsset.textures
            imageIndex = gltfAsset.textures[texIdx].imageIndex; // index into gltfAsset.images
        } else if (!gltfAsset.images.empty()) {
            imageIndex = 0; // fallback: just use the first image in the file
        }

        // Extract the compressed image bytes from whichever variant fastgltf stored them in
        if (imageIndex.has_value()) {
            const fastgltf::Image& img = gltfAsset.images[*imageIndex];
            std::visit(fastgltf::visitor {
                [](auto&) {}, // ignore unsupported data sources
                [&](const fastgltf::sources::Array& array) { // external image or base64 URI stored in static array
                    decodeBytes(array.bytes.data(), array.bytes.size());
                },
                [&](const fastgltf::sources::Vector& vec) { // image stored in std::vector
                    decodeBytes(vec.bytes.data(), vec.bytes.size());
                },
                [&](const fastgltf::sources::ByteView& view) { // image stored in non-owning byte span
                    decodeBytes(view.bytes.data(), view.bytes.size());
                },
                [&](const fastgltf::sources::BufferView& view) { // image embedded inside a .glb binary buffer
                    const auto& bufferView = gltfAsset.bufferViews[view.bufferViewIndex]; // byte slice info
                    const auto& buffer = gltfAsset.buffers[bufferView.bufferIndex]; // actual binary buffer
                    std::visit(fastgltf::visitor {
                        [](auto&) {},
                        [&](const fastgltf::sources::Array& array) {
                            decodeBytes(array.bytes.data() + bufferView.byteOffset, bufferView.byteLength);
                        },
                        [&](const fastgltf::sources::Vector& vec) {
                            decodeBytes(vec.bytes.data() + bufferView.byteOffset, bufferView.byteLength);
                        },
                        [&](const fastgltf::sources::ByteView& bv) {
                            decodeBytes(bv.bytes.data() + bufferView.byteOffset, bufferView.byteLength);
                        }
                    }, buffer.data);
                }
            }, img.data);
        }

        // Fall back to a 1x1 white pixel if the model has no base color texture (like default Suzanne)
        uint8_t whiteFallback[4] = {255, 255, 255, 255};
        const void* pixelSrc = decodedPixels ? static_cast<const void*>(decodedPixels) : whiteFallback;

        // Calculate total RGBA byte size and how many mipmap levels fit in this texture
        VkDeviceSize imageSize = static_cast<VkDeviceSize>(texWidth) * texHeight * 4;
        mipLevels = static_cast<uint32_t>(std::floor(std::log2(std::max(texWidth, texHeight)))) + 1;

        // Create temporary CPU-visible staging buffer and copy pixels into it
        VkBuffer stagingBuffer;
        VkDeviceMemory stagingBufferMemory;
        createBuffer(imageSize, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
            stagingBuffer, stagingBufferMemory);

        void* data;
        vkMapMemory(device, stagingBufferMemory, 0, imageSize, 0, &data);
        memcpy(data, pixelSrc, static_cast<size_t>(imageSize));
        vkUnmapMemory(device, stagingBufferMemory);

        // Free stb_image's decoded buffer if we actually decoded a texture
        if (decodedPixels) {
            stbi_image_free(decodedPixels);
        }

        // create image object and allocate its memory
        createImage(texWidth, texHeight, mipLevels, VK_SAMPLE_COUNT_1_BIT, VK_FORMAT_R8G8B8A8_SRGB, VK_IMAGE_TILING_OPTIMAL, VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, textureImage, textureImageMemory); //updated

        //transition layout to prepare for the copy
        transitionImageLayout(textureImage, VK_FORMAT_R8G8B8A8_SRGB, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, mipLevels);

        //execute copy from the staging buffer
        copyBufferToImage(stagingBuffer, textureImage, static_cast<uint32_t>(texWidth), static_cast<uint32_t>(texHeight));

        /*transition layout to prepare for shader reading

        transitionImageLayout(textureImage,VK_FORMAT_R8G8B8A8_SRGB,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);*/

        // Generate Mipmaps (also transitions all mip levels to SHADER_READ_ONLY_OPTIMAL)
        generateMipmaps(textureImage, VK_FORMAT_R8G8B8A8_SRGB, texWidth, texHeight, mipLevels);

        //cleanup the staging buffer
        vkDestroyBuffer(device, stagingBuffer, nullptr);
        vkFreeMemory(device, stagingBufferMemory, nullptr);
    }

    void createTextureImageView(){
        textureImageView = createImageView(textureImage, VK_FORMAT_R8G8B8A8_SRGB, VK_IMAGE_ASPECT_COLOR_BIT, mipLevels); // view exposing all mip levels
    }

    void createDepthResources(){
        VkFormat depthFormat = findDepthFormat();
        //VkExtent2D swapChainExtent = swapChainExtent(querySwapChainSupport(physicalDevice));
        createImage(swapChainExtent.width, swapChainExtent.height, 1, msaaSamples, depthFormat, VK_IMAGE_TILING_OPTIMAL, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, depthImage, depthImageMemory); //msaa samples

        depthImageView = createImageView(depthImage, depthFormat, VK_IMAGE_ASPECT_DEPTH_BIT, 1); // view for depth aspect only
    }

    void createColorResources(){
        VkFormat colorFormat = swapChainImageFormat;

        // Offscreen multisampled color buffer (TRANSIENT hints GPU it doesn't need to persist after resolving)
        createImage(swapChainExtent.width, swapChainExtent.height, 1, msaaSamples, colorFormat, VK_IMAGE_TILING_OPTIMAL, VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, colorImage, colorImageMemory);
        colorImageView = createImageView(colorImage, colorFormat, VK_IMAGE_ASPECT_COLOR_BIT, 1);
    }

    void createTextureSampler(){ //Visual style of the texture
        VkSamplerCreateInfo samplerInfo{};
        samplerInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;

        //handle zoom in(maginifying) and zoom out (minify)
        samplerInfo.magFilter = VK_FILTER_LINEAR;
        samplerInfo.minFilter = VK_FILTER_LINEAR;

        //handling texture wrapping(xyz axes are called uvw in textures)
        samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;

        //Disable anistropic filtering
        samplerInfo.anisotropyEnable = VK_FALSE;
        samplerInfo.maxAnisotropy = 1.0f;

        //color to return if we choose"clamp to border" address mode
        samplerInfo.borderColor = VK_BORDER_COLOR_INT_OPAQUE_BLACK;

        //use standard Coordinate System (0.0 to 1.0 instead of pixel coordinates)
        samplerInfo.unnormalizedCoordinates = VK_FALSE;

        samplerInfo.compareEnable = VK_FALSE;
        samplerInfo.compareOp = VK_COMPARE_OP_ALWAYS;

        samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR; // smooth trilinear blending between mip levels

        samplerInfo.mipLodBias = 0.0f;
        samplerInfo.minLod = 0.0f; // allow full-resolution mip 0
        samplerInfo.maxLod = static_cast<float>(mipLevels); // allow sampling down to smallest mip

        if (vkCreateSampler(device, &samplerInfo, nullptr, &textureSampler) != VK_SUCCESS){
            throw std::runtime_error("failed to create texture sampler");
        }
    }

    void createDescriptorPool(){
        /* VkDescriptorPoolSize poolSize{};
        poolSize.type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        poolSize.descriptorCount = static_cast<uint32_t>(swapChainImages.size());*/ //Old

        // we now need a pool for UBOs and a pool for image samplers
        std::array<VkDescriptorPoolSize, 2> poolSizes{};
        poolSizes[0].type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        poolSizes[0].descriptorCount = static_cast<uint32_t>(swapChainImages.size());
        poolSizes[1].type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        poolSizes[1].descriptorCount = static_cast<uint32_t>(swapChainImages.size());

        VkDescriptorPoolCreateInfo poolInfo{};
        poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
        poolInfo.poolSizeCount = static_cast<uint32_t>(poolSizes.size());
        poolInfo.pPoolSizes = poolSizes.data();
        poolInfo.maxSets = static_cast<uint32_t>(swapChainImages.size());

        if (vkCreateDescriptorPool(device, &poolInfo, nullptr, &descriptorPool) != VK_SUCCESS){
            throw std::runtime_error("failed to create descriptor pool!");
        }
    }

    void createDescriptorSets(){
        std::vector<VkDescriptorSetLayout> layouts(swapChainImages.size(), descriptorSetLayout); // same layout for every swapchain frame
        VkDescriptorSetAllocateInfo allocInfo{};
        allocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        allocInfo.descriptorPool = descriptorPool;
        allocInfo.descriptorSetCount = static_cast<uint32_t>(swapChainImages.size());
        allocInfo.pSetLayouts = layouts.data();

        descriptorSets.resize(swapChainImages.size());
        if(vkAllocateDescriptorSets(device, &allocInfo, descriptorSets.data()) != VK_SUCCESS){
            throw std::runtime_error("failed to allocate descriptor sets!");
        }

        for(size_t i = 0; i < swapChainImages.size(); i++){
            // Connection 1 :The uniform buffer
            VkDescriptorBufferInfo bufferInfo{};
            bufferInfo.buffer = uniformBuffers[i];
            bufferInfo.offset = 0;
            bufferInfo.range = sizeof(UniformBufferObject);

            /*VkWriteDescriptorSet descriptorWrite{};
            descriptorWrite.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            descriptorWrite.dstSet = descriptorSets[i];
            descriptorWrite.dstBinding = 0;
            descriptorWrite.dstArrayElement = 0;
            descriptorWrite.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
            descriptorWrite.descriptorCount = 1;
            descriptorWrite.pBufferInfo = &bufferInfo;*/

            //connection 2 : The texture Image and sampler
            VkDescriptorImageInfo imageInfo{};
            imageInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            imageInfo.imageView = textureImageView;
            imageInfo.sampler = textureSampler;

            std::array<VkWriteDescriptorSet, 2> descriptorWrites{};

            //plug in The UBO at binding 0
            descriptorWrites[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            descriptorWrites[0].dstSet = descriptorSets[i];
            descriptorWrites[0].dstBinding = 0;
            descriptorWrites[0].dstArrayElement = 0;
            descriptorWrites[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
            descriptorWrites[0].descriptorCount = 1;
            descriptorWrites[0].pBufferInfo = &bufferInfo;

            //plug in the texture at binding 1
            descriptorWrites[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            descriptorWrites[1].dstSet = descriptorSets[i];
            descriptorWrites[1].dstBinding = 1;
            descriptorWrites[1].dstArrayElement = 0;
            descriptorWrites[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            descriptorWrites[1].descriptorCount = 1;
            descriptorWrites[1].pImageInfo = &imageInfo;

            // vkUpdateDescriptorSets(device , 1 , &descriptorWrite , 0 , nullptr); old

            //send both connections to gpu at once
            vkUpdateDescriptorSets(device, static_cast<uint32_t>(descriptorWrites.size()), descriptorWrites.data(), 0, nullptr);
        }
    }

    void updateUniformBuffer(uint32_t currentImage) {
    UniformBufferObject ubo{};

    // Keep the model stationary at the origin (remove the spin animation)
    ubo.model = glm::mat4(1.0f);

    // View matrix: sit at cameraPos and look straight ahead along cameraFront
    ubo.view = glm::lookAt(
        cameraPos,               // camera eye position
        cameraPos + cameraFront, // target point directly in front of the camera
        cameraUp                 // Y-up vector
    );

    // Perspective projection: 45 deg FOV, current aspect ratio, near 0.1, far 100.0
    ubo.proj = glm::perspective(
        glm::radians(45.0f),
        swapChainExtent.width / static_cast<float>(swapChainExtent.height),
        0.1f,
        100.0f
    );

    // Vulkan quirk: flip Y axis once so top of screen is -1 and bottom is +1
    ubo.proj[1][1] *= -1;

    // Copy matrices into persistently mapped GPU memory
    memcpy(uniformBuffersMapped[currentImage], &ubo, sizeof(ubo));
    }   

    void createCommandPool(){
        QueueFamilyIndices queueFamilyIndices = findQueueFamilies(physicalDevice);

        VkCommandPoolCreateInfo poolInfo{};
        poolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;

        //this flag allows us to easily re-record the command buffer every single frame
        poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        poolInfo.queueFamilyIndex = queueFamilyIndices.graphicsFamily.value();

        if (vkCreateCommandPool(device, &poolInfo, nullptr, &commandPool) != VK_SUCCESS){
            throw std::runtime_error("failed to create command pool");
        }
    }

    void createCommandBuffer(){
        VkCommandBufferAllocateInfo allocInfo{};
        allocInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        allocInfo.commandPool = commandPool;

        // primary buffers can be submitted directly to the queue for execution
        allocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        allocInfo.commandBufferCount = 1;

        if (vkAllocateCommandBuffers(device, &allocInfo, &commandBuffer) != VK_SUCCESS){
            throw std::runtime_error("failed to allocate command buffers");
        }
    }

    void recordCommandBuffer(VkCommandBuffer commandBuffer, uint32_t imageIndex){
        //start writing to the work order
        VkCommandBufferBeginInfo beginInfo{};
        beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;

        if (vkBeginCommandBuffer(commandBuffer, &beginInfo) != VK_SUCCESS){
            throw std::runtime_error("failed to begin recording command buffer ");
        }

        //Start the render pass (The Whiteboard Manager)
        VkRenderPassBeginInfo renderPassInfo{};
        renderPassInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        renderPassInfo.renderPass = renderPass;
        renderPassInfo.framebuffer = swapChainFramebuffers[imageIndex];
        renderPassInfo.renderArea.offset = {0, 0};
        renderPassInfo.renderArea.extent = swapChainExtent;

        //Set background color to black
        /* VkClearValue clearColor = {{{0.0f,0.0f,0.0f,1.0f}}};
        renderPassInfo.clearValueCount = 1;
        renderPassInfo.pClearValues = &clearColor;*/ //old

        // clear value for color and clear value for depth
        std::array<VkClearValue, 2> clearValues{};
        clearValues[0].color = {{0.0f, 0.0f, 0.0f, 1.0f}}; // clear background to black
        clearValues[1].depthStencil = {1.0f, 0}; // 1 is absolute furthest depth

        renderPassInfo.clearValueCount = static_cast<uint32_t>(clearValues.size());
        renderPassInfo.pClearValues = clearValues.data();

        //this is a command being written to the buffer , not executed immediately
        vkCmdBeginRenderPass(commandBuffer, &renderPassInfo, VK_SUBPASS_CONTENTS_INLINE);

        //Bind Graphics Pipeline
        vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, graphicsPipeline);

        VkBuffer vertexBuffers[] = {vertexBuffer};
        VkDeviceSize offsets[] = {0};
        vkCmdBindVertexBuffers(commandBuffer, 0, 1, vertexBuffers, offsets); // bind our 3D model vertices

        //vkCmdBindIndexBuffer(commandBuffer, indexBuffer , 0 , VK_INDEX_TYPE_UINT16);
        vkCmdBindIndexBuffer(commandBuffer, indexBuffer, 0, VK_INDEX_TYPE_UINT32); //same reason 3D

        // Bind UBO + texture sampler for this swapchain image
        vkCmdBindDescriptorSets(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout, 0, 1, &descriptorSets[imageIndex], 0, nullptr);

        //Dynamic States
        VkViewport viewport{};
        viewport.x = 0.0f;
        viewport.y = 0.0f;
        viewport.width = static_cast<float>(swapChainExtent.width);
        viewport.height = static_cast<float>(swapChainExtent.height);
        viewport.minDepth = 0.0f;
        viewport.maxDepth = 1.0f;
        vkCmdSetViewport(commandBuffer, 0, 1, &viewport); // update viewport dynamically

        VkRect2D scissor{};
        scissor.offset = {0, 0};
        scissor.extent = swapChainExtent;
        vkCmdSetScissor(commandBuffer, 0, 1, &scissor); // update scissor clip rect dynamically

        vkCmdDrawIndexed(commandBuffer, static_cast<uint32_t>(indices.size()), 1, 0, 0, 0); // drawing our 3D model

        vkCmdEndRenderPass(commandBuffer); //finish render pass

        if (vkEndCommandBuffer(commandBuffer) != VK_SUCCESS){
            throw std::runtime_error("failed to record command buffer");
        }
    }

    void createSyncObjects(){
        VkSemaphoreCreateInfo semaphoreInfo{};
        semaphoreInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;

        VkFenceCreateInfo fenceInfo{};
        fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        fenceInfo.flags = VK_FENCE_CREATE_SIGNALED_BIT; // start signaled so the very first frame doesn't hang forever

        if(vkCreateSemaphore(device, &semaphoreInfo, nullptr, &imageAvailableSemaphore) != VK_SUCCESS ||
           vkCreateSemaphore(device, &semaphoreInfo, nullptr, &renderFinishedSemaphore) != VK_SUCCESS ||
           vkCreateFence(device, &fenceInfo, nullptr, &inFlightFence) != VK_SUCCESS){
            throw std::runtime_error("failed to create synchronization objects for a frame");
        }
    }

    void drawFrame(){
        //wait for the previous frame to finish
        vkWaitForFences(device, 1, &inFlightFence, VK_TRUE, UINT64_MAX);

        //ask swap chain for next available image
        uint32_t imageIndex;
        //vkAcquireNextImageKHR(device, swapChain , UINT64_MAX, imageAvailableSemaphore, VK_NULL_HANDLE, &imageIndex);
        VkResult result = vkAcquireNextImageKHR(device, swapChain, UINT64_MAX, imageAvailableSemaphore, VK_NULL_HANDLE, &imageIndex);

        if (result == VK_ERROR_OUT_OF_DATE_KHR){ // window resized: rebuild swapchain before resetting fence (prevents deadlock!)
            recreateSwapChain();
            return;
        }
        else if(result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR){
            throw std::runtime_error("failed to acquire swap chain image");
        }

        // Only reset the fence AFTER we know we are going to submit work to the GPU
        vkResetFences(device, 1, &inFlightFence);

        updateUniformBuffer(imageIndex); // update spinning/camera matrices for this frame
        //reset work order and record new commands
        vkResetCommandBuffer(commandBuffer, 0);
        recordCommandBuffer(commandBuffer, imageIndex);

        //submit work order to gpu
        VkSubmitInfo submitInfo{};
        submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;

        //wait to draw till image is actually available
        VkSemaphore waitSemaphore[] = {imageAvailableSemaphore};
        VkPipelineStageFlags waitStages[] = {VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT};
        submitInfo.waitSemaphoreCount = 1;
        submitInfo.pWaitSemaphores = waitSemaphore;
        submitInfo.pWaitDstStageMask = waitStages;

        submitInfo.commandBufferCount = 1;
        submitInfo.pCommandBuffers = &commandBuffer;

        // signal the semaphore when drawing is completely finished
        VkSemaphore signalSemaphores[] = {renderFinishedSemaphore};
        submitInfo.signalSemaphoreCount = 1;
        submitInfo.pSignalSemaphores = signalSemaphores;

        if(vkQueueSubmit(graphicsQueue, 1, &submitInfo, inFlightFence) != VK_SUCCESS){
            throw std::runtime_error("failed to submit draw command buffer ");
        }

        //present finished image to the monitor
        VkPresentInfoKHR presentInfo{};
        presentInfo.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
        presentInfo.waitSemaphoreCount = 1;
        presentInfo.pWaitSemaphores = signalSemaphores; // wait for drawing to finish

        VkSwapchainKHR swapChains[] = {swapChain};
        presentInfo.swapchainCount = 1;
        presentInfo.pSwapchains = swapChains;
        presentInfo.pImageIndices = &imageIndex;

        // vkQueuePresentKHR(presentQueue, &presentInfo);
        result = vkQueuePresentKHR(presentQueue, &presentInfo);

        if (result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_SUBOPTIMAL_KHR || framebufferResized){
            framebufferResized = false; // reset resize flag
            recreateSwapChain(); // rebuild swapchain for the new window dimensions
        }
        else if (result != VK_SUCCESS){
            throw std::runtime_error("failed to present swap chain image");
        }
    }

    // Polls keyboard state every frame and moves the camera smoothly using deltaTime
void processInput() {
    // Press ESC to close the window (essential when the cursor is locked!)
    if (glfwGetKey(window, GLFW_KEY_ESCAPE) == GLFW_PRESS) {
        glfwSetWindowShouldClose(window, true);
    }

    float speed = 3.0f * deltaTime; // 3 world units per second
    glm::vec3 cameraRight = glm::normalize(glm::cross(cameraFront, cameraUp)); // vector pointing to camera's right

    if (glfwGetKey(window, GLFW_KEY_W) == GLFW_PRESS) {
        cameraPos += cameraFront * speed; // move forward
    }
    if (glfwGetKey(window, GLFW_KEY_S) == GLFW_PRESS) {
        cameraPos -= cameraFront * speed; // move backward
    }
    if (glfwGetKey(window, GLFW_KEY_A) == GLFW_PRESS) {
        cameraPos -= cameraRight * speed; // strafe left
    }
    if (glfwGetKey(window, GLFW_KEY_D) == GLFW_PRESS) {
        cameraPos += cameraRight * speed; // strafe right
    }
    if (glfwGetKey(window, GLFW_KEY_SPACE) == GLFW_PRESS) {
        cameraPos += cameraUp * speed; // fly straight up
    }
    if (glfwGetKey(window, GLFW_KEY_LEFT_SHIFT) == GLFW_PRESS) {
        cameraPos -= cameraUp * speed; // fly straight down
    }
}

    void setupDebugMessenger(){
        if(!enableValidationLayers) return; // skip in Release mode
        VkDebugUtilsMessengerCreateInfoEXT createInfo;
        populateDebugMessengerCreateInfo(createInfo); //this does all the work of the previous code

        if (CreateDebugUtilsMessengerEXT(instance, &createInfo, nullptr, &debugMessenger) != VK_SUCCESS){
            throw std::runtime_error("failed to set up debug messenger!");
        }
    }

   void mainloop() {
    while (!glfwWindowShouldClose(window)) {
        float currentFrameTime = static_cast<float>(glfwGetTime()); // total seconds since GLFW initialized
        deltaTime = currentFrameTime - lastFrameTime;               // time elapsed since last frame
        lastFrameTime = currentFrameTime;

        glfwPollEvents(); // process mouse movement and window events
        processInput();   // apply WASD / Space / Shift / ESC input
        drawFrame();      // render frame with updated camera
    }
    vkDeviceWaitIdle(device); // wait for GPU to finish before cleanup()
}

    bool checkValidationLayerSupport(){ //Validation layer
        uint32_t layerCount;
        vkEnumerateInstanceLayerProperties(&layerCount, nullptr); // count available layers
        std::vector<VkLayerProperties> availableLayers(layerCount);
        vkEnumerateInstanceLayerProperties(&layerCount, availableLayers.data()); // fetch available layers

        for (const char* layerName : validationLayers) {
            bool layerFound = false;
            for (const auto& layerProperties : availableLayers) {
                if (strcmp(layerName, layerProperties.layerName) == 0) { // exact name match?
                    layerFound = true;
                    break;
                }
            }
            if (!layerFound) {
                return false;
            }
        }
        return true;
    }

    std::vector<const char*> getRequiredExtensions(){
        uint32_t glfwExtensionCount = 0;
        const char** glfwExtensions;
        glfwExtensions = glfwGetRequiredInstanceExtensions(&glfwExtensionCount); // ask GLFW which window extensions it needs
        std::vector<const char*> extensions(glfwExtensions, glfwExtensions + glfwExtensionCount);

        if (enableValidationLayers){
            extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME); // add debug messenger extension in Debug mode
        }
        return extensions;
    }

    // Callback function Vulkan calls whenever validation layers have a message
    static VKAPI_ATTR VkBool32 VKAPI_CALL debugCallback(
        VkDebugUtilsMessageSeverityFlagBitsEXT messageSeverity,
        VkDebugUtilsMessageTypeFlagsEXT messageType,
        const VkDebugUtilsMessengerCallbackDataEXT* pCallbackData,
        void* pUserData){
        std::cerr << "validation layer: " << pCallbackData->pMessage << std::endl;
        return VK_FALSE; // VK_FALSE means don't abort the Vulkan call that triggered this message
    }

    void populateDebugMessengerCreateInfo(VkDebugUtilsMessengerCreateInfoEXT& createInfo){
        createInfo = {};
        createInfo.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
        createInfo.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT |
                                     VK_DEBUG_UTILS_MESSAGE_SEVERITY_VERBOSE_BIT_EXT |
                                     VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT; // log verbose, warning, and error messages
        createInfo.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
                                 VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                                 VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT; // log general, spec violation, and perf messages
        createInfo.pfnUserCallback = debugCallback;
        createInfo.pUserData = nullptr;
    }

    /*uint32_t findQueueFamilies(VkPhysicialDevice device){
    //Logic to find graphics queue family
    }*/ //was just a placeholder

    void createInstance(){
        if (enableValidationLayers && !checkValidationLayerSupport()){
            throw std::runtime_error("validation layers requested, but not availablr");
        }

        VkApplicationInfo appInfo{};
        appInfo.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
        appInfo.pApplicationName = "Hello Triangle :)";
        appInfo.applicationVersion = VK_MAKE_VERSION(1, 0, 0);
        appInfo.pEngineName = "No Engine";
        appInfo.engineVersion = VK_MAKE_VERSION(1, 0, 0);
        appInfo.apiVersion = VK_API_VERSION_1_0;

        VkInstanceCreateInfo createInfo{};
        createInfo.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
        createInfo.pApplicationInfo = &appInfo;

        VkDebugUtilsMessengerCreateInfoEXT debugCreateInfo{};
        if (enableValidationLayers){
            createInfo.enabledLayerCount = static_cast<uint32_t>(validationLayers.size());
            createInfo.ppEnabledLayerNames = validationLayers.data();
            populateDebugMessengerCreateInfo(debugCreateInfo);
            createInfo.pNext = (VkDebugUtilsMessengerCreateInfoEXT*) &debugCreateInfo; // catches errors during vkCreateInstance/vkDestroyInstance too
        }
        else{
            createInfo.enabledLayerCount = 0;
            createInfo.pNext = nullptr;
        }

        auto extensions = getRequiredExtensions();
        createInfo.enabledExtensionCount = static_cast<uint32_t>(extensions.size());
        createInfo.ppEnabledExtensionNames = extensions.data();

        // Print all available instance extensions to console for debugging
        uint32_t extensionCount = 0;
        vkEnumerateInstanceExtensionProperties(nullptr, &extensionCount, nullptr);
        std::vector<VkExtensionProperties> availableExtensions(extensionCount);
        vkEnumerateInstanceExtensionProperties(nullptr, &extensionCount, availableExtensions.data());

        std::cout << "available extensions : \n";
        for (const auto& extension : availableExtensions){
            std::cout << '\t' << extension.extensionName << '\n';
        }

        if (vkCreateInstance(&createInfo, nullptr, &instance) != VK_SUCCESS){
            throw std::runtime_error("failed to create Instance! ");
        }
    }

    // Destroys swapchain + all window-size-dependent resources (MSAA color, depth, framebuffers)
    void cleanSwapChain(){
        vkDestroyImageView(device, colorImageView, nullptr); // destroy MSAA color view
        vkDestroyImage(device, colorImage, nullptr); // destroy MSAA color image
        vkFreeMemory(device, colorImageMemory, nullptr); // free MSAA color memory

        vkDestroyImageView(device, depthImageView, nullptr); // destroy depth view
        vkDestroyImage(device, depthImage, nullptr); // destroy depth image
        vkFreeMemory(device, depthImageMemory, nullptr); // free depth memory

        for (auto framebuffer : swapChainFramebuffers){
            vkDestroyFramebuffer(device, framebuffer, nullptr);
        }
        for (auto imageView : swapChainImageViews){
            vkDestroyImageView(device, imageView, nullptr);
        }
        vkDestroySwapchainKHR(device, swapChain, nullptr);
    }

    // Rebuilds swapchain and attachments whenever the window is resized
    void recreateSwapChain(){
        int width = 0, height = 0;
        glfwGetFramebufferSize(window, &width, &height);

        // Pause if the window is minimized (0x0 framebuffer would crash swapchain creation)
        while(width == 0 || height == 0){
            glfwGetFramebufferSize(window, &width, &height);
            glfwWaitEvents();
        }

        vkDeviceWaitIdle(device); // wait until GPU is done using old swapchain
        cleanSwapChain(); // tear down old swapchain & size-dependent resources

        createSwapChain(); // recreate with new dimensions
        createImageViews();
        createColorResources();
        createDepthResources();
        createFramebuffers();
    }

    void cleanup(){
        /* for (auto framebuffer : swapChainFramebuffers){
            vkDestroyFramebuffer(device, framebuffer, nullptr);
        }*/ //not needed
        cleanSwapChain(); // destroys MSAA color, depth, framebuffers, image views, and swapchain

        // Destroy per-frame uniform buffers and free their memory
        for (size_t i = 0; i < swapChainImages.size(); i++){
            vkDestroyBuffer(device, uniformBuffers[i], nullptr);
            vkFreeMemory(device, uniformBuffersMemory[i], nullptr);
        }

        vkDestroyDescriptorPool(device, descriptorPool, nullptr); // automatically frees all allocated descriptor sets
        vkDestroyCommandPool(device, commandPool, nullptr); // automatically frees all allocated command buffers

        // Destroy frame synchronization primitives
        vkDestroySemaphore(device, renderFinishedSemaphore, nullptr);
        vkDestroySemaphore(device, imageAvailableSemaphore, nullptr);
        vkDestroyFence(device, inFlightFence, nullptr);

        /*for(auto imageView : swapChainImageViews){
            vkDestroyImageView(device, imageView, nullptr);
        }*/ //not needed

        // Destroy geometry buffers, texture resources, and free their GPU memory
        vkDestroyBuffer(device, vertexBuffer, nullptr);
        vkDestroyBuffer(device, indexBuffer, nullptr);
        vkDestroySampler(device, textureSampler, nullptr);
        vkDestroyImageView(device, textureImageView, nullptr);
        vkDestroyImage(device, textureImage, nullptr);
        vkFreeMemory(device, textureImageMemory, nullptr);
        vkFreeMemory(device, indexBufferMemory, nullptr);
        vkFreeMemory(device, vertexBufferMemory, nullptr);

        // Destroy pipeline, descriptor layout, render pass, and logical device
        vkDestroyPipeline(device, graphicsPipeline, nullptr);
        vkDestroyDescriptorSetLayout(device, descriptorSetLayout, nullptr);
        vkDestroyPipelineLayout(device, pipelineLayout, nullptr);
        vkDestroyRenderPass(device, renderPass, nullptr);
        vkDestroyDevice(device, nullptr); // uncommented so validation layers stay happy on exit

        /*vkDestroySwapchainKHR(device, swapChain, nullptr);

        vkDestroyImageView(device , depthImageView , nullptr);
        vkFreeMemory(device , depthImageMemory , nullptr);
        vkDestroyImage(device , depthImage , nullptr);
        vkDestroyImageView(device, colorImageView,nullptr);
        vkDestroyImage(device, colorImage, nullptr);
        vkFreeMemory (device,colorImageMemory, nullptr);*/

        if (enableValidationLayers){
            DestroyDebugUtilsMessengerEXT(instance, debugMessenger, nullptr); // destroy debug messenger before instance
        }
        vkDestroySurfaceKHR(instance, surface, nullptr); // destroy window surface before instance
        vkDestroyInstance(instance, nullptr); // destroy Vulkan instance last
        glfwDestroyWindow(window); // close OS window
        glfwTerminate(); //terminating glfw
    }
};

int main(){
    Application app; // instantiate engine
    try {
        app.run(); // run window + Vulkan + main loop + cleanup
    } catch (const std::exception& e){
        std::cerr << e.what() << std::endl; // print any runtime error to terminal
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}