// SPDX-License-Identifier: GPL-3.0-or-later
#include "vulkan_viewport.hpp"
#include "path_scene.hpp"

#include <volk.h>
#include <GLFW/glfw3.h>
#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_vulkan.h>
#include <glm/vec4.hpp>
#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/gtc/matrix_inverse.hpp>
#include <algorithm>
#include <map>
#include <glm/gtc/quaternion.hpp>
#include <array>
#include <bit>
#include <unordered_map>
#include <cmath>
#include <cstring>
#include <fstream>
#include <chrono>
#include <optional>
#include <tuple>
#include <utility>
#include <limits>
#include <stdexcept>
#include <stb_image_write.h>

namespace meshshade {
namespace {

constexpr auto api_version = VK_API_VERSION_1_1;
constexpr auto depth_format = VK_FORMAT_D32_SFLOAT;
constexpr std::uint32_t min_images = 2;

void check(VkResult result) {
    if (result < 0) throw VulkanError(result);
}

bool has_extension(const std::vector<VkExtensionProperties>& extensions, std::string_view name) {
    return std::ranges::any_of(extensions, [=](const auto& ext) { return name == ext.extensionName; });
}

struct PushConstants {
    glm::mat4 clip;
    glm::vec4 offset_and_mode;
    glm::vec4 color_and_roughness;
    glm::vec4 eye_and_metallic;
    glm::vec4 extra;
};
static_assert(sizeof(PushConstants) == 128);
static_assert(sizeof(PathNode) == 32 && sizeof(PathTriangle) == 144);

struct Buffer {
    VkBuffer handle{};
    VkDeviceMemory memory{};
    VkDeviceSize capacity{};
    std::byte* mapped{};
    bool coherent = true;
};

struct Image {
    VkImage handle{};
    VkDeviceMemory memory{};
    VkImageView view{};
};

enum class Residency { upload, device, readback };

struct Range {
    std::uint32_t first, count;
    std::int32_t vertex;
};

// Meshes are immutable, so one device-local copy serves every frame in flight.
struct GpuMesh {
    std::shared_ptr<const Mesh> source;
    std::size_t block{};
    VkDeviceSize offset{}, size{};
    std::vector<Range> ranges;
    std::uint64_t used{};
};

struct GeometryBlock {
    Buffer buffer;
    VkDeviceSize size{};
    std::map<VkDeviceSize, VkDeviceSize> free;
};

struct Frame {
    VkFramebuffer framebuffer{};
    Image depth, color;
    Buffer instances, lights, texture_upload, staging;
    VkDeviceSize staged{};
    std::uint64_t submission{};
    std::uint64_t raster_triangles{}, raster_draws{};
    std::uint64_t lights_revision = std::numeric_limits<std::uint64_t>::max();
    std::uint64_t material_revision = std::numeric_limits<std::uint64_t>::max();
    VkDescriptorSet path_set{};
    std::uint64_t atlas_version{};
    std::uint64_t history_version{};
    std::uint64_t ray_version{};
    std::uint64_t path_version{};
};

// Resources replaced while earlier frames may still read them.
struct Retired {
    std::uint64_t submission{};
    Buffer buffer;
    Image image;
    VkAccelerationStructureKHR acceleration{};
    std::size_t block{};
    VkDeviceSize offset{}, size{};
};

struct PathHistory {
    Buffer buffer;
    VkExtent2D extent{};
    glm::mat4 clip{};
    glm::vec3 eye{};
    std::uint64_t revision{}, surface{};
    std::uint64_t version{};
    int samples{};
    bool hardware{};
};

constexpr float ground_size = 200.0f;
constexpr std::array<Vertex, 4> ground{{
    {{-ground_size, -ground_size, -0.004f}, {0, 0, 1}},
    {{ ground_size, -ground_size, -0.004f}, {0, 0, 1}},
    {{ ground_size,  ground_size, -0.004f}, {0, 0, 1}},
    {{-ground_size,  ground_size, -0.004f}, {0, 0, 1}},
}};
constexpr std::array<std::uint32_t, 6> ground_indices{0, 1, 2, 0, 2, 3};

} // namespace

struct VulkanViewport::Impl {
    GLFWwindow* window{};
    VkInstance instance{};
    VkDevice device{};
    VkPhysicalDevice physical{};
    VkPhysicalDeviceMemoryProperties memory{};
    VkQueue queue{};
    std::uint32_t family{};
    VkSurfaceKHR surface{};
    VkRenderPass pass{};
    VkSampleCountFlagBits viewport_samples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineLayout layout{};
    VkPipeline pipeline{}, decal_pipeline{};
    VkDescriptorSetLayout path_descriptors{};
    VkPipelineLayout path_layout{};
    VkPipeline path_pipeline{};
    VkPipeline hardware_pipeline{};
    VkPipeline progressive_pipeline{};
    VkPipeline progressive_hardware_pipeline{};
    VkDescriptorPool path_pool{};
    VkDeviceSize storage_alignment = 1;
    Image atlas;
    VkSampler atlas_sampler{};
    std::uint64_t atlas_version{}, atlas_layout{};
    std::vector<std::shared_ptr<const TextureSet>> atlas_contents;
    std::vector<std::vector<int>> smart_slots;
    std::unordered_map<const TextureSet*, std::size_t> atlas_indices;
    std::vector<glm::vec4> atlas_regions;
    VkExtent3D atlas_extent{};
    std::uint32_t max_texture_side{}, max_texture_layers{};
    std::uint64_t max_primitives = UINT32_MAX;
    std::vector<glm::vec4> smart_layers;
    std::uint64_t smart_revision = std::numeric_limits<std::uint64_t>::max();
    bool ray_query{};
    bool progressive{};
    bool mipmaps = true;
    VkDeviceSize max_storage_range{};
    PathHistory history;
    std::uint32_t instance_api = api_version;
    VkDeviceSize ray_scratch_alignment = 1;
    std::uint64_t ray_version{}, ray_content{};
    VkAccelerationStructureKHR top_level{}, bottom_level{};
    VkDeviceSize bottom_size{}, top_size{};
    std::size_t ray_pattern{};
    Buffer ray_indices, ray_instances, ray_scratch, bottom_storage, top_storage;
    Image render_target;
    Buffer readback;
    bool capture_enabled{};
    VkCommandPool render_pool{};
    VkDescriptorSetLayout denoise_descriptors{};
    VkPipelineLayout denoise_layout{};
    VkPipeline denoise_pipeline{};
    VkDescriptorPool denoise_pool{};
    PathScene path;
    Buffer path_nodes, path_triangles;
    std::array<std::uint64_t, 2> path_key{std::numeric_limits<std::uint64_t>::max(), 0};
    // The version follows the buffers and their bindings, the content their data.
    std::uint64_t path_version{}, path_content{};
    std::vector<GeometryBlock> geometry;
    std::unordered_map<const Mesh*, GpuMesh> meshes;
    std::vector<const GpuMesh*> drawn;
    std::shared_ptr<const Mesh> ground_mesh;
    std::uint64_t geometry_tick{};
    std::vector<Retired> retired;
    std::uint64_t submissions{}, completed{};
    ImGui_ImplVulkanH_Window swap;
    std::vector<Frame> frames;
    std::vector<VkFence> acquire_fences;
    std::string gpu;
    bool backend_ready{};
    bool glfw_ready{};
    bool rebuild{};

    ~Impl() {
        if (device) vkDeviceWaitIdle(device);
        if (backend_ready) ImGui_ImplVulkan_Shutdown();
        if (glfw_ready) ImGui_ImplGlfw_Shutdown();
        if (device) {
            clear_frames();
            if (denoise_pool) vkDestroyDescriptorPool(device, denoise_pool, nullptr);
            if (denoise_pipeline) vkDestroyPipeline(device, denoise_pipeline, nullptr);
            if (denoise_layout) vkDestroyPipelineLayout(device, denoise_layout, nullptr);
            if (denoise_descriptors) vkDestroyDescriptorSetLayout(device, denoise_descriptors, nullptr);
            release(render_target);
            release(readback);
            release(history.buffer);
            release(path_nodes);
            release(path_triangles);
            for (auto& block : geometry) release(block.buffer);
            clear_acceleration();
            completed = std::numeric_limits<std::uint64_t>::max();
            meshes.clear();
            std::erase_if(retired, [](const Retired& entry) { return entry.size != 0; });
            collect_retired();
            if (render_pool) vkDestroyCommandPool(device, render_pool, nullptr);
            release(atlas);
            if (atlas_sampler) vkDestroySampler(device, atlas_sampler, nullptr);
            if (path_pool) vkDestroyDescriptorPool(device, path_pool, nullptr);
            if (path_pipeline) vkDestroyPipeline(device, path_pipeline, nullptr);
            if (hardware_pipeline) vkDestroyPipeline(device, hardware_pipeline, nullptr);
            if (progressive_pipeline) vkDestroyPipeline(device, progressive_pipeline, nullptr);
            if (progressive_hardware_pipeline) vkDestroyPipeline(device, progressive_hardware_pipeline, nullptr);
            if (path_layout) vkDestroyPipelineLayout(device, path_layout, nullptr);
            if (path_descriptors) vkDestroyDescriptorSetLayout(device, path_descriptors, nullptr);
            if (decal_pipeline) vkDestroyPipeline(device, decal_pipeline, nullptr);
            if (pipeline) vkDestroyPipeline(device, pipeline, nullptr);
            if (layout) vkDestroyPipelineLayout(device, layout, nullptr);
            if (pass) vkDestroyRenderPass(device, pass, nullptr);
            if (swap.Swapchain) ImGui_ImplVulkanH_DestroyWindow(instance, device, &swap, nullptr);
            vkDestroyDevice(device, nullptr);
        }
        if (surface) vkDestroySurfaceKHR(instance, surface, nullptr);
        if (instance) vkDestroyInstance(instance, nullptr);
    }

    void clear_frames() {
        for (auto& frame : frames) {
            release(frame.instances);
            release(frame.lights);
            release(frame.texture_upload);
            release(frame.staging);
            if (frame.framebuffer) vkDestroyFramebuffer(device, frame.framebuffer, nullptr);
            release(frame.depth);
            release(frame.color);
        }
        frames.clear();
    }

    void release(Buffer& buffer) {
        if (buffer.mapped) vkUnmapMemory(device, buffer.memory);
        if (buffer.handle) vkDestroyBuffer(device, buffer.handle, nullptr);
        if (buffer.memory) vkFreeMemory(device, buffer.memory, nullptr);
        buffer = {};
    }

    void release(Image& image) {
        if (image.view) vkDestroyImageView(device, image.view, nullptr);
        if (image.handle) vkDestroyImage(device, image.handle, nullptr);
        if (image.memory) vkFreeMemory(device, image.memory, nullptr);
        image = {};
    }

    void retire(Buffer& buffer) {
        if (!buffer.handle) return;
        Retired entry{.submission = submissions + 1};
        entry.buffer = std::exchange(buffer, {});
        retired.push_back(entry);
    }

    void retire(Image& image) {
        if (!image.handle) return;
        Retired entry{.submission = submissions + 1};
        entry.image = std::exchange(image, {});
        retired.push_back(entry);
    }

    void retire(VkAccelerationStructureKHR& acceleration) {
        if (!acceleration) return;
        Retired entry{.submission = submissions + 1};
        entry.acceleration = std::exchange(acceleration, VK_NULL_HANDLE);
        retired.push_back(entry);
    }

    void collect_retired() {
        std::erase_if(retired, [&](Retired& entry) {
            if (entry.submission > completed) return false;
            if (entry.acceleration) vkDestroyAccelerationStructureKHR(device, entry.acceleration, nullptr);
            release(entry.buffer);
            release(entry.image);
            if (entry.size) free_geometry(entry.block, entry.offset, entry.size);
            return true;
        });
    }

    void create_image(Image& image, VkExtent2D size, VkFormat format, VkImageUsageFlags usage,
                      std::uint32_t layers, VkImageViewType view_type,
                      VkImageAspectFlags aspect = VK_IMAGE_ASPECT_COLOR_BIT,
                      VkSampleCountFlagBits samples = VK_SAMPLE_COUNT_1_BIT) {
        VkImageCreateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        info.imageType = VK_IMAGE_TYPE_2D;
        info.format = format;
        info.extent = {size.width, size.height, 1};
        info.mipLevels = 1;
        info.arrayLayers = layers;
        info.samples = samples;
        info.usage = usage;
        check(vkCreateImage(device, &info, nullptr, &image.handle));
        VkMemoryRequirements requirements;
        vkGetImageMemoryRequirements(device, image.handle, &requirements);
        VkMemoryAllocateInfo allocate{};
        allocate.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        allocate.allocationSize = requirements.size;
        allocate.memoryTypeIndex = memory_type(requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (usage & VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT) {
            for (std::uint32_t i = 0; i < memory.memoryTypeCount; ++i) {
                if ((requirements.memoryTypeBits & (1u << i)) &&
                    (memory.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_LAZILY_ALLOCATED_BIT)) {
                    allocate.memoryTypeIndex = i;
                    break;
                }
            }
        }
        check(vkAllocateMemory(device, &allocate, nullptr, &image.memory));
        check(vkBindImageMemory(device, image.handle, image.memory, 0));
        VkImageViewCreateInfo view{};
        view.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        view.image = image.handle;
        view.viewType = view_type;
        view.format = format;
        view.subresourceRange = {aspect, 0, 1, 0, layers};
        check(vkCreateImageView(device, &view, nullptr, &image.view));
    }

    std::optional<std::uint32_t> find_memory(std::uint32_t types, VkMemoryPropertyFlags flags) const {
        for (std::uint32_t i = 0; i < memory.memoryTypeCount; ++i)
            if ((types & (1u << i)) && (memory.memoryTypes[i].propertyFlags & flags) == flags) return i;
        return {};
    }

    std::uint32_t memory_type(std::uint32_t types, VkMemoryPropertyFlags flags) const {
        const auto found = find_memory(types, flags);
        if (!found) throw std::runtime_error("No compatible Vulkan memory type");
        return *found;
    }

    void create_instance() {
        check(volkInitialize());
        std::uint32_t count = 0;
        std::vector<const char*> extensions;
        if (window) {
            glfwInitVulkanLoader(vkGetInstanceProcAddr);
            const auto* required = glfwGetRequiredInstanceExtensions(&count);
            if (!required) throw std::runtime_error("GLFW could not find a Vulkan loader");
            extensions.assign(required, required + count);
        }
        check(vkEnumerateInstanceExtensionProperties(nullptr, &count, nullptr));
        std::vector<VkExtensionProperties> available(count);
        check(vkEnumerateInstanceExtensionProperties(nullptr, &count, available.data()));
        VkApplicationInfo app{};
        app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
        app.pApplicationName = "MeshShade";
        instance_api = std::min<std::uint32_t>(VK_API_VERSION_1_2, volkGetInstanceVersion());
        if (instance_api < api_version) throw std::runtime_error("Vulkan 1.1 or newer is required");
        app.apiVersion = instance_api;
        VkInstanceCreateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
        info.pApplicationInfo = &app;
        if (has_extension(available, VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME)) {
            extensions.push_back(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
            info.flags = VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
        }
        info.enabledExtensionCount = static_cast<std::uint32_t>(extensions.size());
        info.ppEnabledExtensionNames = extensions.data();
        check(vkCreateInstance(&info, nullptr, &instance));
        volkLoadInstance(instance);
        if (window) check(glfwCreateWindowSurface(instance, window, nullptr, &surface));
    }

    void create_device(bool compute = false) {
        std::uint32_t count = 0;
        check(vkEnumeratePhysicalDevices(instance, &count, nullptr));
        std::vector<VkPhysicalDevice> devices(count);
        check(vkEnumeratePhysicalDevices(instance, &count, devices.data()));
        int score = 0;
        std::vector<const char*> extensions;
        const std::array ray_extensions{VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME,
            VK_KHR_RAY_QUERY_EXTENSION_NAME, VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME};
        for (auto candidate : devices) {
            VkPhysicalDeviceProperties props;
            vkGetPhysicalDeviceProperties(candidate, &props);
            const int priority = props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 2 : 1;
            if (props.apiVersion < api_version || priority <= score) continue;
            VkFormatProperties depth_support;
            vkGetPhysicalDeviceFormatProperties(candidate, depth_format, &depth_support);
            if (!(depth_support.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT)) continue;
            check(vkEnumerateDeviceExtensionProperties(candidate, nullptr, &count, nullptr));
            std::vector<VkExtensionProperties> supported(count);
            check(vkEnumerateDeviceExtensionProperties(candidate, nullptr, &count, supported.data()));
            if (surface && !has_extension(supported, VK_KHR_SWAPCHAIN_EXTENSION_NAME)) continue;
            vkGetPhysicalDeviceQueueFamilyProperties(candidate, &count, nullptr);
            std::vector<VkQueueFamilyProperties> families(count);
            vkGetPhysicalDeviceQueueFamilyProperties(candidate, &count, families.data());
            for (std::uint32_t i = 0; i < count; ++i) {
                VkBool32 present = VK_TRUE;
                if (surface) check(vkGetPhysicalDeviceSurfaceSupportKHR(candidate, i, surface, &present));
                if (!present || !(families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) ||
                    (compute && !(families[i].queueFlags & VK_QUEUE_COMPUTE_BIT))) continue;
                physical = candidate;
                family = i;
                gpu = props.deviceName;
                score = priority;
                extensions.clear();
                if (surface) extensions.push_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
                if (has_extension(supported, "VK_KHR_portability_subset"))
                    extensions.push_back("VK_KHR_portability_subset");
                ray_query = false;
                if (instance_api >= VK_API_VERSION_1_2 && props.apiVersion >= VK_API_VERSION_1_2 &&
                    std::ranges::all_of(ray_extensions, [&](auto ext) { return has_extension(supported, ext); })) {
                    VkPhysicalDeviceRayQueryFeaturesKHR query{};
                    query.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR;
                    VkPhysicalDeviceAccelerationStructureFeaturesKHR acceleration{};
                    acceleration.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR;
                    acceleration.pNext = &query;
                    VkPhysicalDeviceBufferDeviceAddressFeatures address{};
                    address.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES;
                    address.pNext = &acceleration;
                    VkPhysicalDeviceFeatures2 features{};
                    features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
                    features.pNext = &address;
                    vkGetPhysicalDeviceFeatures2(candidate, &features);
                    ray_query = address.bufferDeviceAddress && acceleration.accelerationStructure && query.rayQuery;
                    if (ray_query) extensions.insert(extensions.end(), ray_extensions.begin(), ray_extensions.end());
                }
                break;
            }
        }
        if (!physical) throw std::runtime_error(compute ? "No compatible Vulkan graphics and compute queue" :
                                                "No compatible Vulkan 1.1 graphics device");
        const float priority = 1;
        VkDeviceQueueCreateInfo queue_info{};
        queue_info.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
        queue_info.queueFamilyIndex = family;
        queue_info.queueCount = 1;
        queue_info.pQueuePriorities = &priority;
        VkDeviceCreateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
        info.queueCreateInfoCount = 1;
        info.pQueueCreateInfos = &queue_info;
        info.enabledExtensionCount = static_cast<std::uint32_t>(extensions.size());
        info.ppEnabledExtensionNames = extensions.data();
        VkPhysicalDeviceFeatures supported_features{};
        vkGetPhysicalDeviceFeatures(physical, &supported_features);
        VkPhysicalDeviceFeatures enabled_features{};
        progressive = window && supported_features.fragmentStoresAndAtomics;
        enabled_features.fragmentStoresAndAtomics = progressive;
        info.pEnabledFeatures = &enabled_features;
        VkPhysicalDeviceRayQueryFeaturesKHR query{};
        query.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR;
        query.rayQuery = VK_TRUE;
        VkPhysicalDeviceAccelerationStructureFeaturesKHR acceleration{};
        acceleration.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR;
        acceleration.pNext = &query;
        acceleration.accelerationStructure = VK_TRUE;
        VkPhysicalDeviceBufferDeviceAddressFeatures address{};
        address.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES;
        address.pNext = &acceleration;
        address.bufferDeviceAddress = VK_TRUE;
        if (ray_query) info.pNext = &address;
        // Slang derives SV_VertexID from the draw parameters.
        VkPhysicalDeviceShaderDrawParametersFeatures parameters{};
        parameters.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_DRAW_PARAMETERS_FEATURES;
        VkPhysicalDeviceFeatures2 supported{};
        supported.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
        supported.pNext = &parameters;
        vkGetPhysicalDeviceFeatures2(physical, &supported);
        parameters.pNext = const_cast<void*>(info.pNext);
        info.pNext = &parameters;
        check(vkCreateDevice(physical, &info, nullptr, &device));
        volkLoadDevice(device);
        vkGetDeviceQueue(device, family, 0, &queue);
        vkGetPhysicalDeviceMemoryProperties(physical, &memory);
        VkPhysicalDeviceProperties props;
        vkGetPhysicalDeviceProperties(physical, &props);
        storage_alignment = props.limits.minStorageBufferOffsetAlignment;
        max_storage_range = props.limits.maxStorageBufferRange;
        max_texture_side = props.limits.maxImageDimension2D;
        max_texture_layers = props.limits.maxImageArrayLayers;
        if (ray_query) {
            VkPhysicalDeviceAccelerationStructurePropertiesKHR accel_props{};
            accel_props.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR;
            VkPhysicalDeviceProperties2 properties{};
            properties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
            properties.pNext = &accel_props;
            vkGetPhysicalDeviceProperties2(physical, &properties);
            max_primitives = accel_props.maxPrimitiveCount;
            ray_scratch_alignment = accel_props.minAccelerationStructureScratchOffsetAlignment;
        }
    }

    void create_pass() {
        const bool multisampled = viewport_samples != VK_SAMPLE_COUNT_1_BIT;
        std::array<VkAttachmentDescription, 3> attachments{};
        attachments[0] = swap.AttachmentDesc;
        attachments[0].format = swap.SurfaceFormat.format;
        if (multisampled) {
            attachments[2] = attachments[0];
            attachments[2].loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
            attachments[0].samples = viewport_samples;
            attachments[0].storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
            attachments[0].finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        }
        attachments[1].format = depth_format;
        attachments[1].samples = viewport_samples;
        attachments[1].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        attachments[1].storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        attachments[1].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        attachments[1].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        attachments[1].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        attachments[1].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        const VkAttachmentReference color{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        const VkAttachmentReference depth{1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
        const VkAttachmentReference resolve{2, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        VkSubpassDescription subpass{};
        subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        subpass.colorAttachmentCount = 1;
        subpass.pColorAttachments = &color;
        subpass.pDepthStencilAttachment = &depth;
        if (multisampled) subpass.pResolveAttachments = &resolve;
        VkSubpassDependency dependency{};
        dependency.srcSubpass = VK_SUBPASS_EXTERNAL;
        dependency.dstSubpass = 0;
        dependency.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                                  VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
        dependency.dstStageMask = dependency.srcStageMask;
        dependency.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        dependency.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                                   VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        VkRenderPassCreateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
        info.attachmentCount = multisampled ? 3 : 2;
        info.pAttachments = attachments.data();
        info.subpassCount = 1;
        info.pSubpasses = &subpass;
        info.dependencyCount = 1;
        info.pDependencies = &dependency;
        check(vkCreateRenderPass(device, &info, nullptr, &pass));
    }

    VkShaderModule shader(const std::filesystem::path& source) const {
        std::ifstream file(source, std::ios::binary | std::ios::ate);
        const auto size = file.tellg();
        if (size < 4 || size % 4 != 0)
            throw std::runtime_error("Cannot load shader " + cymcp::path_utf8(source));
        std::vector<std::uint32_t> code(static_cast<std::size_t>(size) / 4);
        file.seekg(0);
        if (!file.read(reinterpret_cast<char*>(code.data()), size))
            throw std::runtime_error("Cannot read shader " + cymcp::path_utf8(source));
        VkShaderModuleCreateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
        info.codeSize = code.size() * sizeof(std::uint32_t);
        info.pCode = code.data();
        VkShaderModule module{};
        check(vkCreateShaderModule(device, &info, nullptr, &module));
        return module;
    }

    void create_path_descriptors() {
        std::vector bindings{
            VkDescriptorSetLayoutBinding{0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
            VkDescriptorSetLayoutBinding{1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
            VkDescriptorSetLayoutBinding{2, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
            VkDescriptorSetLayoutBinding{3, VK_DESCRIPTOR_TYPE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
            VkDescriptorSetLayoutBinding{5, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        };
        if (ray_query)
            bindings.push_back({4, VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr});
        if (progressive)
            bindings.push_back({6, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr});
        VkDescriptorSetLayoutCreateInfo layout_info{};
        layout_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        layout_info.bindingCount = static_cast<std::uint32_t>(bindings.size());
        layout_info.pBindings = bindings.data();
        check(vkCreateDescriptorSetLayout(device, &layout_info, nullptr, &path_descriptors));
        VkSamplerCreateInfo sampler{};
        sampler.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
        sampler.magFilter = sampler.minFilter = VK_FILTER_LINEAR;
        sampler.addressModeU = sampler.addressModeV = sampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        check(vkCreateSampler(device, &sampler, nullptr, &atlas_sampler));
    }

    VkPipeline& path_variant(bool hardware, bool accumulate) {
        if (accumulate) return hardware ? progressive_hardware_pipeline : progressive_pipeline;
        return hardware ? hardware_pipeline : path_pipeline;
    }

    void create_pipeline(const std::filesystem::path& resources, bool use_path, bool hardware = false,
                         bool accumulate = false, bool decals = false) {
        auto& selected_layout = use_path ? path_layout : layout;
        auto& selected_pipeline = use_path ? path_variant(hardware, accumulate) : decals ? decal_pipeline : pipeline;
        const VkPushConstantRange range{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                                        0, sizeof(PushConstants)};
        VkPipelineLayoutCreateInfo layout_info{};
        layout_info.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        layout_info.pushConstantRangeCount = 1;
        layout_info.pPushConstantRanges = &range;
        layout_info.setLayoutCount = 1;
        layout_info.pSetLayouts = &path_descriptors;
        if (!selected_layout) check(vkCreatePipelineLayout(device, &layout_info, nullptr, &selected_layout));

        struct ShaderSet {
            VkDevice device;
            VkShaderModule vertex{}, fragment{};
            ~ShaderSet() {
                if (vertex) vkDestroyShaderModule(device, vertex, nullptr);
                if (fragment) vkDestroyShaderModule(device, fragment, nullptr);
            }
        } modules{device};
        modules.vertex = shader(resources / (use_path ? "path_preview-vertex.spv" : "viewport-vertex.spv"));
        const char* fragment = "viewport-fragment.spv";
        if (use_path) fragment = hardware ? "path_preview-rayquery.spv" : "path_preview-fragment.spv";
        if (accumulate) fragment = hardware ? "path_preview-progressive-rayquery.spv" : "path_preview-progressive-bvh.spv";
        modules.fragment = shader(resources / fragment);
        const std::array stages{
            VkPipelineShaderStageCreateInfo{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, modules.vertex, "vertexMain", nullptr},
            VkPipelineShaderStageCreateInfo{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, modules.fragment, "fragmentMain", nullptr},
        };
        const VkVertexInputBindingDescription bindings[]{
            {0,sizeof(Vertex),VK_VERTEX_INPUT_RATE_VERTEX},{1,sizeof(glm::vec4)*4,VK_VERTEX_INPUT_RATE_INSTANCE}};
        const std::array attributes{
            VkVertexInputAttributeDescription{0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(Vertex, position)},
            VkVertexInputAttributeDescription{1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(Vertex, normal)},
            VkVertexInputAttributeDescription{2, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(Vertex, uv)},
            VkVertexInputAttributeDescription{3, 0, VK_FORMAT_R32_SFLOAT, offsetof(Vertex, mask)},
            VkVertexInputAttributeDescription{4, 0, VK_FORMAT_R32_SFLOAT, offsetof(Vertex, wear)},
            VkVertexInputAttributeDescription{5,1,VK_FORMAT_R32G32B32A32_SFLOAT,0},
            VkVertexInputAttributeDescription{6,1,VK_FORMAT_R32G32B32A32_SFLOAT,16},
            VkVertexInputAttributeDescription{7,1,VK_FORMAT_R32G32B32A32_SFLOAT,32},
            VkVertexInputAttributeDescription{8,1,VK_FORMAT_R32G32B32A32_SFLOAT,48},
        };
        VkPipelineVertexInputStateCreateInfo vertex{};
        vertex.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
        vertex.vertexBindingDescriptionCount = use_path ? 0 : 2;
        vertex.pVertexBindingDescriptions = bindings;
        vertex.vertexAttributeDescriptionCount = use_path ? 0 : static_cast<std::uint32_t>(attributes.size());
        vertex.pVertexAttributeDescriptions = attributes.data();
        VkPipelineInputAssemblyStateCreateInfo assembly{};
        assembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
        assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo viewport{};
        viewport.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
        viewport.viewportCount = 1;
        viewport.scissorCount = 1;
        VkPipelineRasterizationStateCreateInfo raster{};
        raster.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
        raster.lineWidth = 1;
        VkPipelineMultisampleStateCreateInfo samples{};
        samples.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
        samples.rasterizationSamples = viewport_samples;
        VkPipelineDepthStencilStateCreateInfo depth{};
        depth.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
        depth.depthTestEnable = !use_path;
        depth.depthWriteEnable = !use_path && !decals;
        // Reversed depth keeps float precision over large scenes.
        depth.depthCompareOp = VK_COMPARE_OP_GREATER;
        VkPipelineColorBlendAttachmentState attachment{};
        if (decals) {
            attachment.blendEnable = true;
            attachment.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
            attachment.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
            attachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
            attachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        }
        attachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                    VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
        VkPipelineColorBlendStateCreateInfo blend{};
        blend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
        blend.attachmentCount = 1;
        blend.pAttachments = &attachment;
        constexpr std::array states{VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo dynamic{};
        dynamic.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
        dynamic.dynamicStateCount = static_cast<std::uint32_t>(states.size());
        dynamic.pDynamicStates = states.data();
        VkGraphicsPipelineCreateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
        info.stageCount = static_cast<std::uint32_t>(stages.size());
        info.pStages = stages.data();
        info.pVertexInputState = &vertex;
        info.pInputAssemblyState = &assembly;
        info.pViewportState = &viewport;
        info.pRasterizationState = &raster;
        info.pMultisampleState = &samples;
        info.pDepthStencilState = &depth;
        info.pColorBlendState = &blend;
        info.pDynamicState = &dynamic;
        info.layout = selected_layout;
        info.renderPass = pass;
        check(vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &info, nullptr, &selected_pipeline));
    }

    void resize(int width, int height) {
        check(vkDeviceWaitIdle(device));
        history.samples = 0;
        completed = submissions;
        collect_retired();
        clear_frames();
        if (path_pool) {
            vkDestroyDescriptorPool(device, path_pool, nullptr);
            path_pool = VK_NULL_HANDLE;
        }
        ImGui_ImplVulkanH_CreateOrResizeWindow(instance, physical, device, &swap, family, nullptr,
                                              width, height, min_images, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                                              (capture_enabled ? VK_IMAGE_USAGE_TRANSFER_SRC_BIT : 0));
        frames.resize(swap.ImageCount);
        acquire_fences.assign(swap.SemaphoreCount, VK_NULL_HANDLE);
        create_descriptor_pool(swap.ImageCount);
        for (std::uint32_t i = 0; i < swap.ImageCount; ++i) {
            create_swap_frame(frames[i], swap.Frames[i].BackbufferView);
        }
        rebuild = false;
    }

    void create_descriptor_pool(std::uint32_t count) {
        const std::array sizes{
            VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, (progressive ? 4u : 3u) * count},
            VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, count},
            VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_SAMPLER, count},
            VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, count},
        };
        VkDescriptorPoolCreateInfo pool{};
        pool.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
        pool.maxSets = count;
        pool.poolSizeCount = static_cast<std::uint32_t>(sizes.size() - (ray_query ? 0 : 1));
        pool.pPoolSizes = sizes.data();
        check(vkCreateDescriptorPool(device, &pool, nullptr, &path_pool));
    }

    void create_swap_frame(Frame& frame, VkImageView backbuffer) {
        const VkExtent2D extent{static_cast<std::uint32_t>(swap.Width), static_cast<std::uint32_t>(swap.Height)};
        const bool multisampled = viewport_samples != VK_SAMPLE_COUNT_1_BIT;
        const VkImageUsageFlags transient = multisampled ? VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT : 0;
        create_image(frame.depth, extent, depth_format, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | transient,
                     1, VK_IMAGE_VIEW_TYPE_2D, VK_IMAGE_ASPECT_DEPTH_BIT, viewport_samples);
        if (multisampled)
            create_image(frame.color, extent, swap.SurfaceFormat.format, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | transient,
                         1, VK_IMAGE_VIEW_TYPE_2D, VK_IMAGE_ASPECT_COLOR_BIT, viewport_samples);
        const std::array attachments{multisampled ? frame.color.view : backbuffer, frame.depth.view, backbuffer};
        VkFramebufferCreateInfo framebuffer{};
        framebuffer.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        framebuffer.renderPass = pass;
        framebuffer.attachmentCount = multisampled ? 3 : 2;
        framebuffer.pAttachments = attachments.data();
        framebuffer.width = extent.width;
        framebuffer.height = extent.height;
        framebuffer.layers = 1;
        check(vkCreateFramebuffer(device, &framebuffer, nullptr, &frame.framebuffer));
    }

    void setup_backend() {
        ImGui_ImplVulkan_InitInfo info{};
        info.ApiVersion = instance_api;
        info.Instance = instance;
        info.PhysicalDevice = physical;
        info.Device = device;
        info.QueueFamily = family;
        info.Queue = queue;
        info.DescriptorPoolSize = 32;
        info.MinImageCount = min_images;
        info.ImageCount = swap.ImageCount;
        info.PipelineInfoMain.RenderPass = pass;
        info.PipelineInfoMain.MSAASamples = viewport_samples;
        info.CheckVkResultFn = check;
        backend_ready = ImGui_ImplVulkan_Init(&info);
        if (!backend_ready) throw std::runtime_error("Failed to initialize the ImGui Vulkan backend");
    }

    void initialize(GLFWwindow* target, const std::filesystem::path& resources, bool capture) {
        window = target;
        create_instance();
        create_device();
        if (capture) {
            VkSurfaceCapabilitiesKHR caps{};
            check(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physical, surface, &caps));
            if (!(caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT))
                throw std::runtime_error("This surface cannot capture a viewport frame");
            capture_enabled = true;
        }
        swap.Surface = surface;
        constexpr std::array formats{VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM};
        swap.SurfaceFormat = ImGui_ImplVulkanH_SelectSurfaceFormat(physical, surface, formats.data(),
            static_cast<int>(formats.size()), VK_COLOR_SPACE_SRGB_NONLINEAR_KHR);
        swap.PresentMode = VK_PRESENT_MODE_FIFO_KHR;
        const auto sample_support = [&](VkFormat format, VkImageUsageFlags usage) -> VkSampleCountFlags {
            VkImageFormatProperties props{};
            const auto status = vkGetPhysicalDeviceImageFormatProperties(physical, format, VK_IMAGE_TYPE_2D,
                VK_IMAGE_TILING_OPTIMAL, usage | VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT, 0, &props);
            return status == VK_SUCCESS ? props.sampleCounts : 0;
        };
        const auto supported = sample_support(swap.SurfaceFormat.format, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) &
                               sample_support(depth_format, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT);
        if (supported & VK_SAMPLE_COUNT_4_BIT) viewport_samples = VK_SAMPLE_COUNT_4_BIT;
        else if (supported & VK_SAMPLE_COUNT_2_BIT) viewport_samples = VK_SAMPLE_COUNT_2_BIT;
        create_pass();
        create_path_descriptors();
        create_pipeline(resources, false);
        create_pipeline(resources, false, false, false, true);
        create_pipeline(resources, true);
        if (ray_query) create_pipeline(resources, true, true);
        if (progressive) {
            create_pipeline(resources, true, false, true);
            if (ray_query) create_pipeline(resources, true, true, true);
        }
        int width, height;
        glfwGetFramebufferSize(window, &width, &height);
        resize(std::max(width, 1), std::max(height, 1));
        glfw_ready = ImGui_ImplGlfw_InitForVulkan(window, true);
        if (!glfw_ready) throw std::runtime_error("Failed to initialize the GLFW backend");
        setup_backend();
    }

    // A larger buffer replaces the old one, which frames in flight may still read.
    bool reserve(Buffer& buffer, VkDeviceSize size, VkBufferUsageFlags usage,
                 Residency residency = Residency::upload, bool exact = false) {
        if (size <= buffer.capacity) return false;
        retire(buffer);
        VkBufferCreateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        info.size = exact ? size : size + std::min<VkDeviceSize>(size / 2, 4 * 1024 * 1024);
        info.usage = usage;
        Buffer next;
        try {
            check(vkCreateBuffer(device, &info, nullptr, &next.handle));
            VkMemoryRequirements requirements;
            vkGetBufferMemoryRequirements(device, next.handle, &requirements);
            VkMemoryAllocateInfo allocate{};
            allocate.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
            allocate.allocationSize = requirements.size;
            constexpr VkMemoryPropertyFlags visible = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT;
            if (residency == Residency::device)
                allocate.memoryTypeIndex = memory_type(requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
            else {
                // Reading uncached memory from the CPU is tens of times slower than a copy.
                std::optional<std::uint32_t> type;
                if (residency == Residency::readback) {
                    type = find_memory(requirements.memoryTypeBits, visible | VK_MEMORY_PROPERTY_HOST_CACHED_BIT |
                                                                    VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
                    if (!type) type = find_memory(requirements.memoryTypeBits, visible | VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
                }
                allocate.memoryTypeIndex = type ? *type :
                    memory_type(requirements.memoryTypeBits, visible | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
                next.coherent = memory.memoryTypes[allocate.memoryTypeIndex].propertyFlags &
                                VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
            }
            VkMemoryAllocateFlagsInfo flags{};
            flags.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO;
            flags.flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT;
            if (usage & VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT) allocate.pNext = &flags;
            check(vkAllocateMemory(device, &allocate, nullptr, &next.memory));
            check(vkBindBufferMemory(device, next.handle, next.memory, 0));
            if (residency != Residency::device) {
                void* mapped{};
                check(vkMapMemory(device, next.memory, 0, VK_WHOLE_SIZE, 0, &mapped));
                next.mapped = static_cast<std::byte*>(mapped);
            }
        } catch (...) {
            release(next);
            throw;
        }
        next.capacity = info.size;
        buffer = next;
        return true;
    }

    // Copy through cached memory before any byte-by-byte use.
    std::vector<std::byte> read_back(std::size_t size) const {
        if (!readback.coherent) {
            const VkMappedMemoryRange range{VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE, nullptr, readback.memory, 0, VK_WHOLE_SIZE};
            check(vkInvalidateMappedMemoryRanges(device, 1, &range));
        }
        std::vector<std::byte> pixels(size);
        std::memcpy(pixels.data(), readback.mapped, size);
        return pixels;
    }

    // Copies collected for one frame, then recorded together.
    struct StagedCopy {
        VkBuffer target;
        VkBufferCopy region;
    };

    void begin_staging(Frame& frame, VkDeviceSize bytes) {
        if (frame.staged + bytes > frame.staging.capacity) {
            retire(frame.staging);
            frame.staged = 0;
        }
        reserve(frame.staging, bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
    }

    std::byte* stage(Frame& frame, std::vector<StagedCopy>& copies, VkBuffer target, VkDeviceSize offset, VkDeviceSize size) {
        copies.push_back({target, {frame.staged, offset, size}});
        auto* at = frame.staging.mapped + frame.staged;
        frame.staged += (size + 15) / 16 * 16;
        return at;
    }

    void record_copies(VkCommandBuffer command, Frame& frame, const std::vector<StagedCopy>& copies) const {
        for (const auto& copy : copies) vkCmdCopyBuffer(command, frame.staging.handle, copy.target, 1, &copy.region);
    }

#include "vulkan_geometry.inl"
#include "vulkan_ray_query.inl"

    void prepare_atlas(const Scene& scene, VkCommandBuffer command, Frame& frame) {
        std::vector<std::shared_ptr<const TextureSet>> textures;
        std::unordered_map<const TextureSet*, std::size_t> indices;
        std::map<decltype(TextureSet::images),std::size_t> shared_sets;
        for (const auto& object : scene.objects) {
            if (!object.visible) continue;
            for (std::size_t slot = 0; slot < object.material_count(); ++slot) {
                const auto& set = object.material_at(slot).textures;
                if (!set || indices.contains(set.get())) continue;
                // Separate material records can refer to the same immutable decoded images.
                const auto [it,first]=shared_sets.emplace(set->images,textures.size()*TextureSet::layers);
                if (first) textures.push_back(set);
                indices.emplace(set.get(),it->second);
            }
        }
        if (!atlas.handle || textures != atlas_contents) {
            // Pack distinct images by height, retaining each map's own size and UV repeat boundary.
            struct Region {
                const TextureImage* image;
                std::uint32_t levels = 1, x{}, y{}, page{};
                // Smaller levels are stacked in a column to the right of the full image.
                std::uint32_t width() const { return image->width + (levels > 1 ? image->width / 2 : 0); }
            };
            std::vector<Region> regions;
            std::unordered_map<const TextureImage*, std::size_t> lookup;
            const TextureImage white{1, 1, {255, 255, 255, 255}};
            if (textures.empty()) regions.push_back({&white});
            for (const auto& set : textures) for (const auto& image : set->images)
                if (lookup.emplace(image.get(), 0).second) regions.push_back({image.get()});
            std::stable_sort(regions.begin(), regions.end(), [](const Region& a, const Region& b) {
                return a.image->height > b.image->height;
            });
            std::uint32_t width = 1, height = 1;
            std::size_t area = 0;
            for (auto& region : regions) {
                // Halve until the short side is one texel. Images too wide for the column keep one level.
                if (mipmaps && region.image->width + region.image->width / 2 <= max_texture_side)
                    region.levels = std::bit_width(std::min(region.image->width, region.image->height));
                if (region.image->width > max_texture_side || region.image->height > max_texture_side)
                    throw std::length_error("Texture exceeds Vulkan maxImageDimension2D (" +
                                            std::to_string(max_texture_side) + ")");
                width = std::max(width, region.width());
                area += std::size_t(region.width()) * region.image->height;
            }
            // Widen short shelves for many small source maps before starting another page.
            while (width < max_texture_side && area > std::size_t(width) * max_texture_side)
                width = std::min(max_texture_side, width * 2);
            std::uint32_t x = 0, y = 0, page = 0, row = 0;
            for (std::size_t i = 0; i < regions.size(); ++i) {
                auto& region = regions[i];
                const auto& image = *region.image;
                lookup[&image] = i;
                if (x + region.width() > width) { x = 0; y += row; row = 0; }
                if (y + image.height > max_texture_side) {
                    x = y = row = 0;
                    if (++page >= max_texture_layers)
                        throw std::length_error("Texture atlas exceeds the device's Vulkan array layer capacity");
                }
                region.x = x;
                region.y = y;
                region.page = page;
                x += region.width();
                row = std::max(row, image.height);
                height = std::max(height, y + row);
            }
            const bool recreate = !atlas.handle || width != atlas_extent.width || height != atlas_extent.height ||
                                  page + 1 != atlas_extent.depth;
            if (recreate) {
                retire(atlas);
                atlas_extent = {width, height, page + 1};
                create_image(atlas, {width, height}, VK_FORMAT_R8G8B8A8_UNORM,
                    VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, page + 1, VK_IMAGE_VIEW_TYPE_2D_ARRAY);
                ++atlas_version;
            }
            std::vector<glm::vec4> metadata;
            std::vector<bool> resident(regions.size());
            for (const auto& set : textures) for (const auto& image : set->images) {
                const auto index = lookup.at(image.get());
                const auto& region = regions[index];
                const glm::vec4 rect(region.x, region.y, image->width, image->height);
                const glm::vec4 info(region.page, 1.f / float(width), 1.f / float(height), region.levels);
                const auto pos = metadata.size();
                if (!recreate && pos + 1 < atlas_regions.size() && atlas_regions[pos] == rect &&
                    atlas_regions[pos + 1] == info && image == atlas_contents[pos / (2 * TextureSet::layers)]
                        ->images[pos / 2 % TextureSet::layers]) resident[index] = true;
                metadata.push_back(rect);
                metadata.push_back(info);
            }
            std::vector<VkBufferImageCopy> copies;
            VkDeviceSize bytes = 0;
            for (std::size_t i = 0; i < regions.size(); ++i) {
                if (resident[i]) continue;
                const auto& r = regions[i];
                VkBufferImageCopy copy{};
                copy.bufferOffset = bytes;
                copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, r.page, 1};
                copy.imageOffset = {static_cast<int>(r.x), static_cast<int>(r.y), 0};
                copy.imageExtent = {r.image->width, r.image->height, 1};
                copies.push_back(copy);
                bytes += r.image->rgba.size();
            }
            if (bytes) {
                reserve(frame.texture_upload, bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
                std::size_t offset = 0;
                for (std::size_t i = 0; i < regions.size(); ++i) {
                    if (resident[i]) continue;
                    const auto& pixels = regions[i].image->rgba;
                    std::memcpy(frame.texture_upload.mapped + offset, pixels.data(), pixels.size());
                    offset += pixels.size();
                }
                VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, nullptr,
                    recreate ? VkAccessFlags{0} : VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                    recreate ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED,
                    atlas.handle, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, page + 1}};
                vkCmdPipelineBarrier(command, recreate ? VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT : VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                                     VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);
                vkCmdCopyBufferToImage(command, frame.texture_upload.handle, atlas.handle,
                                       VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, static_cast<std::uint32_t>(copies.size()), copies.data());
                auto layout_now = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
                for (std::uint32_t level = 1;; ++level) {
                    std::vector<VkImageBlit> blits;
                    for (std::size_t i = 0; i < regions.size(); ++i) {
                        const auto& r = regions[i];
                        if (resident[i] || level >= r.levels) continue;
                        const auto w = static_cast<int>(r.image->width), h = static_cast<int>(r.image->height);
                        const auto rect = [&](std::uint32_t at, VkOffset3D (&box)[2]) {
                            int left = static_cast<int>(r.x), top = static_cast<int>(r.y);
                            if (at) left += w;
                            for (std::uint32_t k = 1; k < at; ++k) top += h >> k;
                            box[0] = {left, top, 0};
                            box[1] = {left + (w >> at), top + (h >> at), 1};
                        };
                        VkImageBlit blit{};
                        blit.srcSubresource = blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, r.page, 1};
                        rect(level - 1, blit.srcOffsets);
                        rect(level, blit.dstOffsets);
                        blits.push_back(blit);
                    }
                    if (blits.empty()) break;
                    // Both sides of the copy are in one image, so each level waits for the previous one.
                    barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
                    barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
                    barrier.oldLayout = layout_now;
                    barrier.newLayout = layout_now = VK_IMAGE_LAYOUT_GENERAL;
                    vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                         0, 0, nullptr, 0, nullptr, 1, &barrier);
                    vkCmdBlitImage(command, atlas.handle, VK_IMAGE_LAYOUT_GENERAL, atlas.handle, VK_IMAGE_LAYOUT_GENERAL,
                                   static_cast<std::uint32_t>(blits.size()), blits.data(), VK_FILTER_LINEAR);
                }
                barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
                barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
                barrier.oldLayout = layout_now;
                barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
                vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                                     0, 0, nullptr, 0, nullptr, 1, &barrier);
            }
            if (metadata != atlas_regions)
                for (auto& f : frames) f.lights_revision = std::numeric_limits<std::uint64_t>::max();
            atlas_regions = std::move(metadata);
            ++atlas_layout;
            atlas_contents = std::move(textures);
        }
        // Aliases can change even when no new atlas upload is needed.
        atlas_indices = std::move(indices);
        if (!frame.path_set) {
            VkDescriptorSetAllocateInfo info{};
            info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
            info.descriptorPool = path_pool;
            info.descriptorSetCount = 1;
            info.pSetLayouts = &path_descriptors;
            check(vkAllocateDescriptorSets(device, &info, &frame.path_set));
        }
        if (frame.atlas_version == atlas_version) return;
        const std::array views{VkDescriptorImageInfo{VK_NULL_HANDLE, atlas.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
                               VkDescriptorImageInfo{atlas_sampler, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED}};
        const std::array types{VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, VK_DESCRIPTOR_TYPE_SAMPLER};
        std::array<VkWriteDescriptorSet, 2> writes{};
        for (std::uint32_t i = 0; i < writes.size(); ++i) {
            writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes[i].dstSet = frame.path_set;
            writes[i].dstBinding = 2 + i;
            writes[i].descriptorCount = 1;
            writes[i].descriptorType = types[i];
            writes[i].pImageInfo = &views[i];
        }
        vkUpdateDescriptorSets(device, static_cast<std::uint32_t>(writes.size()), writes.data(), 0, nullptr);
        frame.atlas_version = atlas_version;
    }

    std::size_t path_capacity(bool hardware) const {
        const auto capacity = max_storage_range / sizeof(PathTriangle);
        return hardware ? std::min<std::uint64_t>(capacity, max_primitives) : capacity;
    }

    void upload_path(VkCommandBuffer command, Frame& frame, const Scene& scene, bool hardware) {
        const auto revision = scene.display_revision ? scene.display_revision : scene.content_revision;
        const std::array<std::uint64_t, 2> key{revision, atlas_layout};
        if (path_key != key) {
            const auto count = count_triangles(scene);
            if (count > path_capacity(hardware))
                throw std::length_error("Scene has " + std::to_string(count) +
                    " triangles. This Vulkan device supports " + std::to_string(path_capacity(hardware)) +
                    " in the path buffer. Hide objects or use raster rendering.");
            const auto old_nodes = path.nodes.size(), old_triangles = path.triangles.size();
            auto changes = update_path_scene(path, scene, atlas_indices, smart_slots, hardware);
            path_key = key;
            const auto nodes_size = std::max<std::size_t>(1, path.nodes.size()) * sizeof(PathNode);
            const auto triangle_size = std::max<std::size_t>(1, path.triangles.size()) * sizeof(PathTriangle);
            bool rebind = !path_version || old_nodes != path.nodes.size() || old_triangles != path.triangles.size();
            rebind |= reserve(path_nodes, nodes_size, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
                                                      VK_BUFFER_USAGE_TRANSFER_DST_BIT, Residency::device);
            VkBufferUsageFlags usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
            if (hardware) usage |= VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR |
                                   VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
            if (reserve(path_triangles, triangle_size, usage, Residency::device)) {
                rebind = true;
                changes.triangles.clear();
                if (!path.triangles.empty()) changes.triangles.push_back({0, path.triangles.size()});
                changes.geometry = true;
            }
            if (rebind) ++path_version;
            if (changes.geometry) ++path_content;
            VkDeviceSize bytes = path.nodes.size() * sizeof(PathNode);
            for (const auto& [first, size] : changes.triangles) bytes += size * sizeof(PathTriangle);
            if (bytes) {
                begin_staging(frame, bytes);
                std::vector<StagedCopy> copies;
                if (!path.nodes.empty()) {
                    const auto size = path.nodes.size() * sizeof(PathNode);
                    std::memcpy(stage(frame, copies, path_nodes.handle, 0, size), path.nodes.data(), size);
                }
                for (const auto& [first, size] : changes.triangles)
                    std::memcpy(stage(frame, copies, path_triangles.handle, first * sizeof(PathTriangle),
                                      size * sizeof(PathTriangle)), path.triangles.data() + first, size * sizeof(PathTriangle));
                // Frames in flight share these buffers. Wait for their reads, then expose the new data.
                VkPipelineStageFlags readers = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
                VkAccessFlags reads = VK_ACCESS_SHADER_READ_BIT;
                if (hardware) {
                    readers |= VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR;
                    reads |= VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR;
                }
                VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, 0, VK_ACCESS_TRANSFER_WRITE_BIT};
                vkCmdPipelineBarrier(command, readers, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &barrier, 0, nullptr, 0, nullptr);
                record_copies(command, frame, copies);
                barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
                barrier.dstAccessMask = reads;
                vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TRANSFER_BIT, readers, 0, 1, &barrier, 0, nullptr, 0, nullptr);
            }
        }
        if (frame.path_version == path_version) return;
        const std::array buffers{
            VkDescriptorBufferInfo{path_nodes.handle, 0, std::max<std::size_t>(1, path.nodes.size()) * sizeof(PathNode)},
            VkDescriptorBufferInfo{path_triangles.handle, 0, std::max<std::size_t>(1, path.triangles.size()) * sizeof(PathTriangle)}};
        std::array<VkWriteDescriptorSet, 2> writes{};
        for (std::uint32_t slot = 0; slot < writes.size(); ++slot) {
            auto& write = writes[slot];
            write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            write.dstSet = frame.path_set;
            write.dstBinding = slot;
            write.descriptorCount = 1;
            write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            write.pBufferInfo = &buffers[slot];
        }
        vkUpdateDescriptorSets(device, static_cast<std::uint32_t>(writes.size()), writes.data(), 0, nullptr);
        frame.path_version = path_version;
    }

    void prepare_smart_layers(const Scene& scene) {
        const auto revision = scene.display_revision ? scene.display_revision : scene.content_revision;
        if (smart_revision == revision) return;
        smart_slots.assign(scene.objects.size(), {});
        smart_layers.clear();
        std::map<std::tuple<float,int,int>,int> parallax_slots;
        for (std::size_t i = 0; i < scene.objects.size(); ++i) {
            const auto& object = scene.objects[i];
            smart_slots[i].assign(object.material_count(), -1);
            if (!object.visible || object.mesh->vertices.empty() || render_mesh(object)->vertices.empty()) continue;
            for (std::size_t slot = 0; slot < object.material_count(); ++slot) {
                const auto& mat = object.material_at(slot);
                const bool pom = mat.parallax.depth > 0 && mat.unpainted_textures && mat.texture_files &&
                                 mat.texture_files->contains("height");
                if (!pom && !mat.coating && !mat.shaderixel) continue;
                if (pom && !mat.coating && !mat.shaderixel) {
                    const auto key=std::tuple{mat.parallax.depth,mat.parallax.min_steps,mat.parallax.max_steps};
                    const auto [it,first]=parallax_slots.emplace(key,static_cast<int>(26+smart_layers.size()));
                    if (!first) {smart_slots[i][slot]=it->second;continue;}
                }
                // Immediately before every smart-material record, including height-only slots.
                smart_layers.push_back({pom ? mat.parallax.depth : 0.f, float(mat.parallax.min_steps),
                                        float(mat.parallax.max_steps), 0.f});
                if (pom) {
                    smart_slots[i][slot] = static_cast<int>(25 + smart_layers.size());
                    smart_layers.emplace_back(0.f);
                    smart_layers.emplace_back(0.f);
                }
                if (mat.coating && mat.unpainted_textures) {
                    if (pom) smart_layers.resize(smart_layers.size()-2);
                    const auto& c = *mat.coating;
                    smart_slots[i][slot] = static_cast<int>(25 + smart_layers.size());
                    // Negative layer count identifies the fixed coating shader.
                    smart_layers.push_back({c.alloy, -1.f - c.vertex_wear});
                    smart_layers.push_back({c.oxide, c.values.back()});
                    for (int j = 0; j < 12; j += 4)
                        smart_layers.push_back({c.values[j], c.values[j+1], c.values[j+2], c.values[j+3]});
                    continue;
                }
                if (!mat.shaderixel) continue;
                const auto& layers = mat.shaderixel->at("layers");
                if (layers.size() < 2) continue;
                const auto begin = smart_layers.size() - (pom ? 2 : 0);
                smart_layers.resize(begin + 2);
                int count = 0;
                for (std::size_t j = 1; j < std::min<std::size_t>(layers.size(), 32); ++j) {
                    const auto& layer = layers[j];
                    const auto mask = layer.value("mask", cymcp::Json::object());
                    const auto type = mask.value("type", 7);
                    if (type > 7 && type != 11 && type != 12) continue;
                    const auto& rgb = layer.at("color");
                    smart_layers.push_back({rgb[0].get<float>(), rgb[1].get<float>(), rgb[2].get<float>(),
                                            layer.at("rough").get<float>()});
                    smart_layers.push_back({layer.at("metal").get<float>(), static_cast<float>(type),
                                            mask.value("invert", false) ? 1.f : 0.f, mask.value("dir", 0.f)});
                    smart_layers.push_back({mask.value("amount", .5f), mask.value("contrast", 4.f),
                                            mask.value("noise", .3f), mask.value("scale", 6.f)});
                    smart_layers.push_back({mask.value("seed", 0.f), 0, 0, 0});
                    ++count;
                }
                if (!count) {
                    smart_layers.resize(begin + (pom ? 2 : 0));
                    continue;
                }
                const auto& mesh = *render_mesh(object);
                auto low = mesh.vertices.front().position, high = low;
                for (const auto& vertex : mesh.vertices) {
                    low = glm::min(low, vertex.position);
                    high = glm::max(high, vertex.position);
                }
                const auto center = (low + high) * 0.5f;
                float radius = 0;
                for (const auto& vertex : mesh.vertices)
                    radius = std::max(radius, glm::length(vertex.position - center));
                smart_layers[begin] = {center, static_cast<float>(count)};
                smart_layers[begin + 1] = {(high - low) * 0.5f, 1.f / std::max(radius, 1e-8f)};
                smart_slots[i][slot] = static_cast<int>(25 + begin);
            }
        }
        smart_revision = revision;
    }

    void upload_lights(Frame& frame, const Scene& scene, std::span<const glm::vec4> walk = {}) {
        const auto revision = scene.display_revision ? scene.display_revision : scene.content_revision;
        if (frame.lights_revision == scene.revision && frame.material_revision == revision) return;
        prepare_smart_layers(scene);
        std::vector<glm::vec4> data(25);
        data[0].y = scene.sky;
        std::size_t count = 0;
        for (const auto& light : scene.lights) {
            if (light.kind == "off" || light.intensity == 0) continue;
            const auto kind = light.kind == "sun" ? 1.f : light.kind == "point" ? 2.f : 3.f;
            const auto offset = 1 + count++ * 3;
            data[offset] = {light.vector, kind};
            data[offset + 1] = {light.color, light.intensity};
            data[offset + 2].x = light.radius;
        }
        data[0].x = static_cast<float>(count);
        data.insert(data.end(), smart_layers.begin(), smart_layers.end());
        data[0].z = static_cast<float>(data.size());
        data.insert(data.end(), atlas_regions.begin(), atlas_regions.end());
        if (!walk.empty()) data.assign(walk.begin(), walk.end());
        const auto bytes = data.size() * sizeof(glm::vec4);
        if (bytes > max_storage_range) throw std::length_error("Material metadata exceeds the Vulkan storage range");
        reserve(frame.lights, bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        std::memcpy(frame.lights.mapped, data.data(), bytes);
        const VkDescriptorBufferInfo buffer{frame.lights.handle, 0, bytes};
        const VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, frame.path_set,
            5, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &buffer, nullptr};
        vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
        frame.lights_revision = scene.revision;
        frame.material_revision = revision;
    }

    VkRect2D framebuffer_rect(const ViewRect& rect, const ImDrawData& ui) const {
        const auto pixel = [](float x, int limit) { return std::clamp(static_cast<int>(std::lround(x)), 0, limit); };
        const int x = pixel(rect.x * ui.FramebufferScale.x, swap.Width);
        const int y = pixel(rect.y * ui.FramebufferScale.y, swap.Height);
        const int right = pixel((rect.x + rect.width) * ui.FramebufferScale.x, swap.Width);
        const int bottom = pixel((rect.y + rect.height) * ui.FramebufferScale.y, swap.Height);
        return {{x, y}, {static_cast<std::uint32_t>(std::max(0, right - x)),
                         static_cast<std::uint32_t>(std::max(0, bottom - y))}};
    }

    bool prepare_history(VkCommandBuffer command, Frame& frame, VkExtent2D extent, const ViewCamera& camera,
                         std::uint64_t revision, std::uint64_t display, bool hardware) {
        const VkDeviceSize bytes = static_cast<VkDeviceSize>(extent.width) * extent.height * sizeof(glm::vec4);
        if (!progressive || !bytes || bytes > max_storage_range) {
            history.samples = 0;
            return false;
        }
        if (bytes > history.buffer.capacity) {
            reserve(history.buffer, bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, Residency::device);
            ++history.version;
            history.samples = 0;
        } else {
            const VkMemoryBarrier visibility{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr,
                VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT};
            vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                                 0, 1, &visibility, 0, nullptr, 0, nullptr);
        }
        if (history.extent.width != extent.width || history.extent.height != extent.height) ++history.version;
        if (frame.history_version != history.version) {
            const VkDescriptorBufferInfo buffer{history.buffer.handle, 0, bytes};
            const VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, frame.path_set,
                6, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &buffer, nullptr};
            vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
            frame.history_version = history.version;
        }
        if (history.extent.width != extent.width || history.extent.height != extent.height ||
            history.clip != camera.clip || history.eye != camera.eye ||
            history.revision != revision || history.surface != display || history.hardware != hardware)
            history.samples = 0;
        history.extent = extent;
        history.clip = camera.clip;
        history.eye = camera.eye;
        history.revision = revision;
        history.surface = display;
        history.hardware = hardware;
        return true;
    }

    bool hide_grid = false;

    void draw_scene(VkCommandBuffer cmd, Frame& frame, const Scene& scene, const VkRect2D& scissor,
                    const ViewCamera& camera, bool use_path, bool hardware, int samples = 3,
                    bool accumulate = false, const VkRect2D* tile = nullptr) {
        if (!scissor.extent.width || !scissor.extent.height) return;
        const VkViewport viewport{static_cast<float>(scissor.offset.x), static_cast<float>(scissor.offset.y),
            static_cast<float>(scissor.extent.width), static_cast<float>(scissor.extent.height), 0, 1};
        vkCmdSetViewport(cmd, 0, 1, &viewport);
        vkCmdSetScissor(cmd, 0, 1, tile ? tile : &scissor);
        if (use_path) {
            const PushConstants push{glm::inverse(camera.clip), {camera.eye, std::bit_cast<float>(static_cast<std::uint32_t>(path.nodes.size()))},
                                     {viewport.width, viewport.height, viewport.x, viewport.y}, {},
                                     {0, static_cast<float>(samples), static_cast<float>(history.samples),
                                      std::ranges::any_of(scene.objects, [](auto& o) { return o.visible && o.decal; }) ? 1.f : 0.f}};
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, path_variant(hardware, accumulate));
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, path_layout, 0, 1,
                                    &frame.path_set, 0, nullptr);
            vkCmdPushConstants(cmd, path_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                               0, sizeof(push), &push);
            vkCmdDraw(cmd, 3, 1, 0, 0);
            return;
        }
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &frame.path_set, 0, nullptr);
        struct Instance {
            glm::vec4 offset{};
            glm::vec4 x{1,0,0,1},y{0,1,0,1},z{0,0,1,1};
        };
        struct Batch {
            const GpuMesh* mesh;
            Range range;
            PushConstants constants;
            std::vector<Instance> transforms;
        };
        std::vector<Batch> batches;
        std::map<std::tuple<const GpuMesh*,std::uint32_t,std::array<std::uint32_t,32>>,std::size_t> identical;
        frame.raster_triangles=frame.raster_draws=0;
        PushConstants push{camera.clip, {0, 0, 0, 2}, {}, {camera.eye, 0}, {-1, -1, 0, 0}};
        batches.push_back({drawn[0],drawn[0]->ranges[0],push,{Instance{}}});
        const auto append=[&](std::size_t i) {
            const auto& object=scene.objects[i];
            const auto* mesh=drawn[i+1];
            if (!mesh) return;
            Instance transform;
            if (render_mesh(object)==effective_mesh(object)) {
                const auto rotation=object_orientation(object.rotation);
                transform.x={rotation*glm::vec3(1,0,0),object.scale.x};
                transform.y={rotation*glm::vec3(0,1,0),object.scale.y};
                transform.z={rotation*glm::vec3(0,0,1),object.scale.z};
            }
            push.extra.z=object.decal?1.f+object.decal->opacity:0.f;
            push.extra.w=static_cast<float>(object.mask_color); // Exact for 24 bits.
            push.offset_and_mode.w=!camera.walk_lighting.empty()?4.f:object.show_skin_weights?3.f:object.id==scene.selected?1.f:0.f;
            for (std::size_t slot=0;slot<mesh->ranges.size();++slot) {
                const auto& range=mesh->ranges[slot];
                if (!range.count) continue;
                const auto& mat=object.material_at(slot);
                push.color_and_roughness={mat.render_color(),mat.render_roughness()};
                push.eye_and_metallic.w=mat.render_metallic();
                push.extra.x=mat.textures?static_cast<float>(atlas_indices.at(mat.textures.get())):-1.f;
                push.extra.y=static_cast<float>(smart_slots[i][slot]);
                auto index=batches.size();
                if (!object.decal) {
                    const auto key=std::make_tuple(mesh,range.first,std::bit_cast<std::array<std::uint32_t,32>>(push));
                    index=identical.try_emplace(key,index).first->second;
                }
                if (index==batches.size()) batches.push_back({mesh,range,push,{}});
                for (std::uint32_t copy=0;copy<object.array_count;++copy) {
                    transform.offset={object.position+object.array_step*float(copy),0};
                    batches[index].transforms.push_back(transform);
                    frame.raster_triangles+=range.count/3;
                }
            }
        };
        std::vector<std::size_t> overlays;
        for (std::size_t i=0;i<scene.objects.size();++i) if (scene.objects[i].visible) {
            if (scene.objects[i].decal) overlays.push_back(i);
            else append(i);
        }
        const auto first_overlay=batches.size();
        std::stable_sort(overlays.begin(),overlays.end(),[&](auto a,auto b) {
            return scene.objects[a].decal->order<scene.objects[b].decal->order;
        });
        for (auto i:overlays) append(i);
        std::size_t count=0;
        for (const auto& batch:batches) count+=batch.transforms.size();
        if (count>UINT32_MAX) throw std::runtime_error("Too many raster instances");
        reserve(frame.instances,count*sizeof(Instance),VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
        const VkDeviceSize start=0;
        vkCmdBindVertexBuffers(cmd,1,1,&frame.instances.handle,&start);
        VkBuffer bound{};
        std::uint32_t first=0;
        for (std::size_t i=0;i<batches.size();++i) {
            // Batch zero is the editor grid. From below it would depth-occlude
            // the entire underside, including in isolated inspection captures.
            if (i==0 && (hide_grid || !camera.grid || camera.eye.z<ground[0].position.z)) continue;
            if (i==first_overlay) vkCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,decal_pipeline);
            const auto& batch=batches[i];
            const auto& range=batch.range;
            const auto size=static_cast<std::uint32_t>(batch.transforms.size());
            if (const auto buffer=geometry[batch.mesh->block].buffer.handle; buffer!=bound) {
                bound=buffer;
                vkCmdBindVertexBuffers(cmd,0,1,&bound,&start);
                vkCmdBindIndexBuffer(cmd,bound,0,VK_INDEX_TYPE_UINT32);
            }
            std::memcpy(frame.instances.mapped+first*sizeof(Instance),batch.transforms.data(),size*sizeof(Instance));
            vkCmdPushConstants(cmd,layout,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof(push),&batch.constants);
            vkCmdDrawIndexed(cmd,range.count,size,range.first,range.vertex,first);
            first+=size;
        }
        frame.raster_draws=batches.size()-1;
    }

#include "vulkan_denoise.inl"
#include "vulkan_offscreen.inl"

    void record_capture(VkCommandBuffer command, VkImage image) {
        const VkExtent2D size{static_cast<std::uint32_t>(swap.Width), static_cast<std::uint32_t>(swap.Height)};
        reserve(readback, static_cast<VkDeviceSize>(size.width) * size.height * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                Residency::readback);
        VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, nullptr,
            VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
            VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_QUEUE_FAMILY_IGNORED,
            VK_QUEUE_FAMILY_IGNORED, image, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
        vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             0, 0, nullptr, 0, nullptr, 1, &barrier);
        VkBufferImageCopy copy{};
        copy.imageExtent = {size.width, size.height, 1};
        copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        vkCmdCopyImageToBuffer(command, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback.handle, 1, &copy);
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        barrier.dstAccessMask = 0;
        barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        barrier.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        const VkMemoryBarrier host{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_TRANSFER_WRITE_BIT,
                                   VK_ACCESS_HOST_READ_BIT};
        vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             VK_PIPELINE_STAGE_HOST_BIT | VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                             0, 1, &host, 0, nullptr, 1, &barrier);
    }

    void write_capture(const std::filesystem::path& output) const {
        const auto size = static_cast<std::size_t>(swap.Width) * swap.Height * 4;
        auto pixels = read_back(size);
        if (swap.SurfaceFormat.format == VK_FORMAT_B8G8R8A8_UNORM ||
            swap.SurfaceFormat.format == VK_FORMAT_B8G8R8A8_SRGB)
            for (std::size_t i = 0; i < size; i += 4) std::swap(pixels[i], pixels[i + 2]);
        const auto write = [](void* context, void* data, int count) {
            static_cast<std::ofstream*>(context)->write(static_cast<const char*>(data), count);
        };
        std::ofstream file(output, std::ios::binary | std::ios::trunc);
        if (!stbi_write_png_to_func(write, &file, swap.Width, swap.Height, 4, pixels.data(), swap.Width * 4) || !file)
            throw std::runtime_error("Could not save the editor capture");
    }

    // Recording stopped midway: uploads noted as resident never reached the GPU, and the acquired image is lost.
    void abandon_frame() {
        rebuild = true;
        if (vkDeviceWaitIdle(device) != VK_SUCCESS) return;
        completed = submissions;
        meshes.clear();
        drawn.clear();
        std::erase_if(retired, [&](Retired& entry) { return entry.size != 0; });
        for (auto& block : geometry) release(block.buffer);
        geometry.clear();
        release(atlas);
        atlas_contents.clear();
        atlas_regions.clear();
        smart_revision = std::numeric_limits<std::uint64_t>::max();
        path = {};
        path_key = {std::numeric_limits<std::uint64_t>::max(), 0};
        release(path_nodes);
        release(path_triangles);
        clear_acceleration();
        release(history.buffer);
        history.samples = 0;
    }

    bool render(ImDrawData* ui, const Scene& scene, const ViewRect& view, const ViewCamera& camera, bool use_path,
                const std::filesystem::path& capture) {
        int width, height;
        glfwGetFramebufferSize(window, &width, &height);
        if (width <= 0 || height <= 0) return false;
        if (rebuild || width != swap.Width || height != swap.Height) {
            const auto old_count = swap.ImageCount;
            resize(width, height);
            if (swap.ImageCount != old_count) {
                ImGui_ImplVulkan_Shutdown();
                backend_ready = false;
                setup_backend();
            }
        }
        const auto slot = swap.SemaphoreIndex;
        if (acquire_fences[slot])
            check(vkWaitForFences(device, 1, &acquire_fences[slot], VK_TRUE, UINT64_MAX));
        const auto acquired = swap.FrameSemaphores[slot].ImageAcquiredSemaphore;
        auto result = vkAcquireNextImageKHR(device, swap.Swapchain, UINT64_MAX, acquired,
                                            VK_NULL_HANDLE, &swap.FrameIndex);
        rebuild = result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_SUBOPTIMAL_KHR;
        if (result == VK_ERROR_OUT_OF_DATE_KHR) return false;
        check(result);

        auto& swap_frame = swap.Frames[swap.FrameIndex];
        auto& frame = frames[swap.FrameIndex];
        check(vkWaitForFences(device, 1, &swap_frame.Fence, VK_TRUE, UINT64_MAX));
        completed = std::max(completed, frame.submission);
        collect_retired();
        // A single large upload should not hold memory for the rest of the session.
        if (frame.staging.capacity > 64 * 1024 * 1024 && !frame.staged) release(frame.staging);
        frame.staged = 0;
        check(vkResetCommandPool(device, swap_frame.CommandPool, 0));
        const auto cmd = swap_frame.CommandBuffer;
        VkCommandBufferBeginInfo begin{};
        begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        check(vkBeginCommandBuffer(cmd, &begin));
        prepare_atlas(scene, cmd, frame);
        upload_lights(frame, scene, camera.walk_lighting);
        if (use_path) upload_path(cmd, frame, scene, ray_query);
        else prepare_geometry(cmd, frame, scene, camera.eye);
        const bool hardware = use_path && ray_query && !path.triangles.empty();
        if (hardware) prepare_acceleration(cmd, frame);
        const auto rect = framebuffer_rect(view, *ui);
        const bool accumulate = use_path && prepare_history(cmd, frame, rect.extent, camera, scene.revision,
            scene.display_revision ? scene.display_revision : scene.content_revision, hardware);
        const int samples = accumulate ? std::min(2, preview_sample_limit - history.samples) : 3;
        VkClearValue clear[2]{};
        clear[0].color = {{0.094f, 0.099f, 0.101f, 1.0f}};
        clear[1].depthStencil = {0.0f, 0};
        VkRenderPassBeginInfo render{};
        render.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        render.renderPass = pass;
        render.framebuffer = frame.framebuffer;
        render.renderArea.extent = {static_cast<std::uint32_t>(swap.Width), static_cast<std::uint32_t>(swap.Height)};
        render.clearValueCount = 2;
        render.pClearValues = clear;
        vkCmdBeginRenderPass(cmd, &render, VK_SUBPASS_CONTENTS_INLINE);
        draw_scene(cmd, frame, scene, rect, camera, use_path, hardware, samples, accumulate);
        ImGui_ImplVulkan_RenderDrawData(ui, cmd);
        vkCmdEndRenderPass(cmd);
        if (!capture.empty()) record_capture(cmd, swap_frame.Backbuffer);
        check(vkEndCommandBuffer(cmd));

        const auto complete = swap.FrameSemaphores[swap.FrameIndex].RenderCompleteSemaphore;
        const VkPipelineStageFlags acquire_stage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        VkSubmitInfo submit{};
        submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        submit.waitSemaphoreCount = 1;
        submit.pWaitSemaphores = &acquired;
        submit.pWaitDstStageMask = &acquire_stage;
        submit.commandBufferCount = 1;
        submit.pCommandBuffers = &cmd;
        submit.signalSemaphoreCount = 1;
        submit.pSignalSemaphores = &complete;
        check(vkResetFences(device, 1, &swap_frame.Fence));
        check(vkQueueSubmit(queue, 1, &submit, swap_frame.Fence));
        frame.submission = ++submissions;
        if (accumulate) history.samples += samples;
        acquire_fences[slot] = swap_frame.Fence;
        VkPresentInfoKHR present{};
        present.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
        present.waitSemaphoreCount = 1;
        present.pWaitSemaphores = &complete;
        present.swapchainCount = 1;
        present.pSwapchains = &swap.Swapchain;
        present.pImageIndices = &swap.FrameIndex;
        result = vkQueuePresentKHR(queue, &present);
        if (!capture.empty()) {
            check(vkWaitForFences(device, 1, &swap_frame.Fence, VK_TRUE, UINT64_MAX));
            write_capture(capture);
        }
        if (result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_SUBOPTIMAL_KHR) rebuild = true;
        else check(result);
        swap.SemaphoreIndex = (slot + 1) % swap.SemaphoreCount;
        return result == VK_SUCCESS || result == VK_SUBOPTIMAL_KHR;
    }
};

VulkanViewport::VulkanViewport(GLFWwindow* window, const std::filesystem::path& resources, bool capture)
    : impl_(std::make_unique<Impl>()) {
    impl_->initialize(window, resources, capture);
}

VulkanViewport::~VulkanViewport() = default;

bool VulkanViewport::render(ImDrawData* ui, const Scene& scene, const ViewRect& view,
                            const ViewCamera& camera, bool path_preview, const std::filesystem::path& capture) {
    try {
        return impl_->render(ui, scene, view, camera, path_preview, capture);
    } catch (...) {
        impl_->abandon_frame();
        throw;
    }
}

const std::string& VulkanViewport::device_name() const { return impl_->gpu; }

std::size_t VulkanViewport::path_capacity() const { return impl_->path_capacity(impl_->ray_query); }
bool VulkanViewport::hardware_ray_query() const { return impl_->ray_query; }

int VulkanViewport::preview_samples() const { return impl_->history.samples; }

cymcp::Json VulkanViewport::render_file(const std::filesystem::path& resources, const Scene& scene,
                                       const ViewCamera& camera, const RenderRequest& request) {
    Impl renderer;
    return renderer.render_file(resources, scene, camera, request);
}

} // namespace meshshade
