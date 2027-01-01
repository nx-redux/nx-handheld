#pragma once

// Minimal Vulkan 1.1 + libretro_vulkan ABI definitions (LP64 / aarch64).
// Keeps minarch free of external Vulkan SDK header dependencies in the tg5040 sysroot.

#include <stdbool.h>
#include <stdint.h>

typedef uint32_t VkFlags;
typedef uint32_t VkBool32;
typedef uint64_t VkDeviceSize;
typedef int32_t VkResult;

typedef struct VkInstance_T* VkInstance;
typedef struct VkPhysicalDevice_T* VkPhysicalDevice;
typedef struct VkDevice_T* VkDevice;
typedef struct VkQueue_T* VkQueue;
typedef struct VkCommandBuffer_T* VkCommandBuffer;
typedef uint64_t VkSurfaceKHR;
typedef uint64_t VkDeviceMemory;
typedef uint64_t VkImage;
typedef uint64_t VkImageView;
typedef uint64_t VkCommandPool;
typedef uint64_t VkFence;
typedef uint64_t VkSemaphore;

typedef void (*PFN_vkVoidFunction)(void);
typedef PFN_vkVoidFunction (*PFN_vkGetInstanceProcAddr)(VkInstance, const char*);
typedef PFN_vkVoidFunction (*PFN_vkGetDeviceProcAddr)(VkDevice, const char*);

#define VK_SUCCESS 0
#define VK_MAKE_VERSION(major, minor, patch) (((major) << 22) | ((minor) << 12) | (patch))
#define VK_STRUCTURE_TYPE_APPLICATION_INFO 0
#define VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO 1
#define VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO 2
#define VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO 3
#define VK_STRUCTURE_TYPE_SUBMIT_INFO 4
#define VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO 5
#define VK_STRUCTURE_TYPE_FENCE_CREATE_INFO 8
#define VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO 9
#define VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO 14
#define VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO 39
#define VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO 40
#define VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO 42
#define VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER 45
#define VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO 1000127001
#define VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO 1000072001
#define VK_STRUCTURE_TYPE_EXPORT_MEMORY_ALLOCATE_INFO 1000072002
#define VK_STRUCTURE_TYPE_IMPORT_MEMORY_FD_INFO_KHR 1000074000
#define VK_STRUCTURE_TYPE_MEMORY_FD_PROPERTIES_KHR 1000074001
#define VK_STRUCTURE_TYPE_MEMORY_GET_FD_INFO_KHR 1000074002
#define VK_STRUCTURE_TYPE_EXPORT_SEMAPHORE_CREATE_INFO 1000077000
#define VK_STRUCTURE_TYPE_SEMAPHORE_GET_FD_INFO_KHR 1000079001
#define VK_STRUCTURE_TYPE_IMAGE_DRM_FORMAT_MODIFIER_LIST_CREATE_INFO_EXT 1000158003

#define VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT 0x00000200
#define VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_SYNC_FD_BIT 0x00000010
#define VK_IMAGE_TYPE_2D 1
#define VK_FORMAT_R8G8B8A8_UNORM 37
#define VK_FORMAT_R8G8B8A8_SRGB 43
#define VK_FORMAT_B8G8R8A8_UNORM 44
#define VK_FORMAT_B8G8R8A8_SRGB 50
#define VK_IMAGE_TILING_LINEAR 1
#define VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT 1000158000
#define VK_ERROR_INVALID_DRM_FORMAT_MODIFIER_PLANE_LAYOUT_EXT (-1000158000)
#define VK_IMAGE_USAGE_TRANSFER_DST_BIT 0x00000002
#define VK_IMAGE_USAGE_SAMPLED_BIT 0x00000004
#define VK_SHARING_MODE_EXCLUSIVE 0
#define VK_IMAGE_LAYOUT_UNDEFINED 0
#define VK_IMAGE_LAYOUT_GENERAL 1
#define VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL 6
#define VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL 7
#define VK_IMAGE_ASPECT_COLOR_BIT 1
#define VK_IMAGE_ASPECT_MEMORY_PLANE_0_BIT_EXT 0x80
#define VK_QUEUE_GRAPHICS_BIT 1
#define VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT 1
#define VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT 0x1
#define VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT 0x80
#define VK_PIPELINE_STAGE_TRANSFER_BIT 0x1000
#define VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT 0x2000
#define VK_PIPELINE_STAGE_ALL_COMMANDS_BIT 0x10000
#define VK_ACCESS_SHADER_READ_BIT 0x20
#define VK_ACCESS_TRANSFER_READ_BIT 0x800
#define VK_ACCESS_TRANSFER_WRITE_BIT 0x1000
#define VK_ACCESS_MEMORY_WRITE_BIT 0x10000
#define VK_QUEUE_FAMILY_IGNORED (~0U)
#define VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT 0x2
#define VK_COMMAND_BUFFER_LEVEL_PRIMARY 0
#define VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT 1
#define VK_FENCE_CREATE_SIGNALED_BIT 1

#define DRM_FORMAT_ARGB8888 (('A') | ((uint32_t)'R' << 8) | ((uint32_t)'2' << 16) | ((uint32_t)'4' << 24))
#define DRM_FORMAT_ABGR8888 (('A') | ((uint32_t)'B' << 8) | ((uint32_t)'2' << 16) | ((uint32_t)'4' << 24))
#define DRM_FORMAT_MOD_LINEAR 0ull

typedef struct {
	char extensionName[256];
	uint32_t specVersion;
} VkExtensionProperties;

typedef struct {
	uint32_t sType;
	const void* pNext;
	const char* pApplicationName;
	uint32_t applicationVersion;
	const char* pEngineName;
	uint32_t engineVersion;
	uint32_t apiVersion;
} VkApplicationInfo;

typedef struct {
	uint32_t sType;
	const void* pNext;
	VkFlags flags;
	const VkApplicationInfo* pApplicationInfo;
	uint32_t enabledLayerCount;
	const char* const* ppEnabledLayerNames;
	uint32_t enabledExtensionCount;
	const char* const* ppEnabledExtensionNames;
} VkInstanceCreateInfo;

typedef struct {
	VkFlags queueFlags;
	uint32_t queueCount;
	uint32_t timestampValidBits;
	uint32_t minImageTransferGranularity[3];
} VkQueueFamilyProperties;

typedef struct {
	uint32_t sType;
	const void* pNext;
	VkFlags flags;
	uint32_t queueFamilyIndex;
	uint32_t queueCount;
	const float* pQueuePriorities;
} VkDeviceQueueCreateInfo;

typedef struct {
	uint32_t sType;
	const void* pNext;
	VkFlags flags;
	uint32_t queueCreateInfoCount;
	const VkDeviceQueueCreateInfo* pQueueCreateInfos;
	uint32_t enabledLayerCount;
	const char* const* ppEnabledLayerNames;
	uint32_t enabledExtensionCount;
	const char* const* ppEnabledExtensionNames;
	const void* pEnabledFeatures;
} VkDeviceCreateInfo;

typedef struct {
	VkFlags propertyFlags;
	uint32_t heapIndex;
} VkMemoryType;

typedef struct {
	VkDeviceSize size;
	VkFlags flags;
} VkMemoryHeap;

typedef struct {
	uint32_t memoryTypeCount;
	VkMemoryType memoryTypes[32];
	uint32_t memoryHeapCount;
	VkMemoryHeap memoryHeaps[16];
} VkPhysicalDeviceMemoryProperties;

typedef struct {
	uint32_t width, height, depth;
} VkExtent3D;

typedef struct {
	int32_t x, y, z;
} VkOffset3D;

typedef struct {
	uint32_t sType;
	const void* pNext;
	VkFlags flags;
	uint32_t imageType;
	uint32_t format;
	VkExtent3D extent;
	uint32_t mipLevels;
	uint32_t arrayLayers;
	uint32_t samples;
	uint32_t tiling;
	VkFlags usage;
	uint32_t sharingMode;
	uint32_t queueFamilyIndexCount;
	const uint32_t* pQueueFamilyIndices;
	uint32_t initialLayout;
} VkImageCreateInfo;

typedef struct {
	uint32_t r, g, b, a;
} VkComponentMapping;

typedef struct {
	uint32_t aspectMask;
	uint32_t baseMipLevel;
	uint32_t levelCount;
	uint32_t baseArrayLayer;
	uint32_t layerCount;
} VkImageSubresourceRange;

typedef struct {
	uint32_t sType;
	const void* pNext;
	VkFlags flags;
	VkImage image;
	uint32_t viewType;
	uint32_t format;
	VkComponentMapping components;
	VkImageSubresourceRange subresourceRange;
} VkImageViewCreateInfo;

typedef struct {
	uint32_t sType;
	const void* pNext;
	VkFlags handleTypes;
} VkExternalMemoryImageCreateInfo;

typedef struct {
	uint32_t sType;
	const void* pNext;
	uint32_t drmFormatModifierCount;
	const uint64_t* pDrmFormatModifiers;
} VkImageDrmFormatModifierListCreateInfoEXT;

typedef struct {
	uint32_t sType;
	const void* pNext;
	VkFlags handleTypes;
} VkExportMemoryAllocateInfo;

typedef struct {
	uint32_t sType;
	const void* pNext;
	VkImage image;
	uint64_t buffer;
} VkMemoryDedicatedAllocateInfo;

typedef struct {
	VkDeviceSize size;
	VkDeviceSize alignment;
	uint32_t memoryTypeBits;
} VkMemoryRequirements;

typedef struct {
	uint32_t sType;
	const void* pNext;
	VkDeviceSize allocationSize;
	uint32_t memoryTypeIndex;
} VkMemoryAllocateInfo;

typedef struct {
	uint32_t sType;
	const void* pNext;
	VkDeviceMemory memory;
	uint32_t handleType;
} VkMemoryGetFdInfoKHR;

typedef struct {
	uint32_t sType;
	const void* pNext;
	uint32_t handleType;
	int fd;
} VkImportMemoryFdInfoKHR;

typedef struct {
	uint32_t sType;
	void* pNext;
	uint32_t memoryTypeBits;
} VkMemoryFdPropertiesKHR;

typedef struct {
	uint32_t aspectMask;
	uint32_t mipLevel;
	uint32_t arrayLayer;
} VkImageSubresource;

typedef struct {
	VkDeviceSize offset;
	VkDeviceSize size;
	VkDeviceSize rowPitch;
	VkDeviceSize arrayPitch;
	VkDeviceSize depthPitch;
} VkSubresourceLayout;

typedef struct {
	uint32_t aspectMask;
	uint32_t mipLevel;
	uint32_t baseArrayLayer;
	uint32_t layerCount;
} VkImageSubresourceLayers;

typedef struct {
	VkImageSubresourceLayers srcSubresource;
	VkOffset3D srcOffset;
	VkImageSubresourceLayers dstSubresource;
	VkOffset3D dstOffset;
	VkExtent3D extent;
} VkImageCopy;

typedef struct {
	uint32_t sType;
	const void* pNext;
	VkFlags srcAccessMask;
	VkFlags dstAccessMask;
	uint32_t oldLayout;
	uint32_t newLayout;
	uint32_t srcQueueFamilyIndex;
	uint32_t dstQueueFamilyIndex;
	VkImage image;
	VkImageSubresourceRange subresourceRange;
} VkImageMemoryBarrier;

typedef struct {
	uint32_t sType;
	const void* pNext;
	VkFlags flags;
	uint32_t queueFamilyIndex;
} VkCommandPoolCreateInfo;

typedef struct {
	uint32_t sType;
	const void* pNext;
	VkCommandPool commandPool;
	uint32_t level;
	uint32_t commandBufferCount;
} VkCommandBufferAllocateInfo;

typedef struct {
	uint32_t sType;
	const void* pNext;
	VkFlags flags;
	const void* pInheritanceInfo;
} VkCommandBufferBeginInfo;

typedef struct {
	uint32_t sType;
	const void* pNext;
	VkFlags flags;
} VkFenceCreateInfo;

typedef struct {
	uint32_t sType;
	const void* pNext;
	VkFlags flags;
} VkSemaphoreCreateInfo;

typedef struct {
	uint32_t sType;
	const void* pNext;
	VkFlags handleTypes;
} VkExportSemaphoreCreateInfo;

typedef struct {
	uint32_t sType;
	const void* pNext;
	VkSemaphore semaphore;
	uint32_t handleType;
} VkSemaphoreGetFdInfoKHR;

typedef struct {
	uint32_t sType;
	const void* pNext;
	uint32_t waitSemaphoreCount;
	const VkSemaphore* pWaitSemaphores;
	const VkFlags* pWaitDstStageMask;
	uint32_t commandBufferCount;
	const VkCommandBuffer* pCommandBuffers;
	uint32_t signalSemaphoreCount;
	const VkSemaphore* pSignalSemaphores;
} VkSubmitInfo;

// --- libretro_vulkan.h v5 / negotiation v2 ABI (matches libretro_vulkan.h byte-for-byte) ---
#define LR_VK_IFACE_TYPE 0
#define LR_VK_IFACE_VERSION 5
#define LR_VK_NEG_TYPE 0

struct lr_vulkan_image {
	VkImageView image_view;
	uint32_t image_layout;
	VkImageViewCreateInfo create_info;
};

struct lr_vulkan_context {
	VkPhysicalDevice gpu;
	VkDevice device;
	VkQueue queue;
	uint32_t queue_family_index;
	VkQueue presentation_queue;
	uint32_t presentation_queue_family_index;
};

typedef const VkApplicationInfo* (*lr_get_app_info_t)(void);
typedef bool (*lr_create_device_t)(
	struct lr_vulkan_context* context, VkInstance instance, VkPhysicalDevice gpu,
	VkSurfaceKHR surface, PFN_vkGetInstanceProcAddr get_instance_proc_addr,
	const char** required_device_extensions, unsigned num_required_device_extensions,
	const char** required_device_layers, unsigned num_required_device_layers,
	const void* required_features);
typedef void (*lr_destroy_device_t)(void);
typedef VkInstance (*lr_create_instance_wrapper_t)(void* opaque, const VkInstanceCreateInfo* create_info);
typedef VkInstance (*lr_create_instance_t)(
	PFN_vkGetInstanceProcAddr get_instance_proc_addr, const VkApplicationInfo* app,
	lr_create_instance_wrapper_t wrapper, void* opaque);
typedef VkDevice (*lr_create_device_wrapper_t)(
	VkPhysicalDevice gpu, void* opaque, const VkDeviceCreateInfo* create_info);
typedef bool (*lr_create_device2_t)(
	struct lr_vulkan_context* context, VkInstance instance, VkPhysicalDevice gpu,
	VkSurfaceKHR surface, PFN_vkGetInstanceProcAddr get_instance_proc_addr,
	lr_create_device_wrapper_t wrapper, void* opaque);

struct lr_vk_negotiation {
	int interface_type;
	unsigned interface_version;
	lr_get_app_info_t get_application_info;
	lr_create_device_t create_device;
	lr_destroy_device_t destroy_device;
	lr_create_instance_t create_instance;
	lr_create_device2_t create_device2;
};

typedef void (*lr_set_image_t)(void* handle, const struct lr_vulkan_image* image,
							   uint32_t num_semaphores, const VkSemaphore* semaphores,
							   uint32_t src_queue_family);
typedef uint32_t (*lr_get_sync_index_t)(void* handle);
typedef uint32_t (*lr_get_sync_index_mask_t)(void* handle);
typedef void (*lr_set_cmd_bufs_t)(void* handle, uint32_t num_cmd, const VkCommandBuffer* cmd);
typedef void (*lr_wait_sync_index_t)(void* handle);
typedef void (*lr_lock_queue_t)(void* handle);
typedef void (*lr_unlock_queue_t)(void* handle);
typedef void (*lr_set_signal_sem_t)(void* handle, VkSemaphore sem);

struct lr_vk_interface {
	int interface_type;
	unsigned interface_version;
	void* handle;
	VkInstance instance;
	VkPhysicalDevice gpu;
	VkDevice device;
	PFN_vkGetDeviceProcAddr get_device_proc_addr;
	PFN_vkGetInstanceProcAddr get_instance_proc_addr;
	VkQueue queue;
	unsigned queue_index;
	lr_set_image_t set_image;
	lr_get_sync_index_t get_sync_index;
	lr_get_sync_index_mask_t get_sync_index_mask;
	lr_set_cmd_bufs_t set_command_buffers;
	lr_wait_sync_index_t wait_sync_index;
	lr_lock_queue_t lock_queue;
	lr_unlock_queue_t unlock_queue;
	lr_set_signal_sem_t set_signal_semaphore;
};
