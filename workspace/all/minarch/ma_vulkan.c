#define _GNU_SOURCE
#include "ma_vulkan.h"

#include <dlfcn.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "hwr_plat.h"

// Minimal Vulkan 1.1 + libretro_vulkan ABI definitions (LP64 / aarch64).
// Keeps minarch free of external Vulkan SDK header dependencies in the tg5040 sysroot.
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
#define VK_STRUCTURE_TYPE_MEMORY_GET_FD_INFO_KHR 1000074002
#define VK_STRUCTURE_TYPE_EXPORT_SEMAPHORE_CREATE_INFO 1000077000
#define VK_STRUCTURE_TYPE_SEMAPHORE_GET_FD_INFO_KHR 1000079001

#define VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT 0x00000200
#define VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_SYNC_FD_BIT 0x00000010
#define VK_IMAGE_TYPE_2D 1
#define VK_FORMAT_R8G8B8A8_UNORM 37
#define VK_FORMAT_R8G8B8A8_SRGB 43
#define VK_FORMAT_B8G8R8A8_UNORM 44
#define VK_FORMAT_B8G8R8A8_SRGB 50
#define VK_IMAGE_TILING_LINEAR 1
#define VK_IMAGE_USAGE_TRANSFER_DST_BIT 0x00000002
#define VK_IMAGE_USAGE_SAMPLED_BIT 0x00000004
#define VK_SHARING_MODE_EXCLUSIVE 0
#define VK_IMAGE_LAYOUT_UNDEFINED 0
#define VK_IMAGE_LAYOUT_GENERAL 1
#define VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL 6
#define VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL 7
#define VK_IMAGE_ASPECT_COLOR_BIT 1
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

// --- Bridge state ---
#define VK_RING_SIZE 3
#define VK_MAX_WAIT_SEMS 8
#define VK_MAX_CORE_CMDS 16

typedef struct {
	VkImage image;
	VkDeviceMemory memory;
	VkCommandBuffer cmd;
	VkFence fence;
	VkSemaphore sync_sem;
	unsigned gl_tex;
	void* egl_image;
	bool inited;
	bool in_flight;
	pthread_mutex_t fence_mu;
	bool fence_mu_inited;
} VKSlot;

static struct {
	bool active;
	bool device_alive;
	bool use_sync_fd;
	void* lib;
	PFN_vkGetInstanceProcAddr gipa;
	PFN_vkGetDeviceProcAddr gdpa;

	// Instance procs
	VkResult (*vkEnumerateInstanceExtensionProperties)(const char*, uint32_t*, VkExtensionProperties*);
	VkResult (*vkEnumerateDeviceExtensionProperties)(VkPhysicalDevice, const char*, uint32_t*, VkExtensionProperties*);
	VkResult (*vkCreateInstance)(const VkInstanceCreateInfo*, const void*, VkInstance*);
	void (*vkDestroyInstance)(VkInstance, const void*);
	VkResult (*vkEnumeratePhysicalDevices)(VkInstance, uint32_t*, VkPhysicalDevice*);
	void (*vkGetPhysicalDeviceMemoryProperties)(VkPhysicalDevice, VkPhysicalDeviceMemoryProperties*);
	void (*vkGetPhysicalDeviceQueueFamilyProperties)(VkPhysicalDevice, uint32_t*, VkQueueFamilyProperties*);
	VkResult (*vkCreateDevice)(VkPhysicalDevice, const VkDeviceCreateInfo*, const void*, VkDevice*);

	// Device procs
	void (*vkDestroyDevice)(VkDevice, const void*);
	void (*vkGetDeviceQueue)(VkDevice, uint32_t, uint32_t, VkQueue*);
	VkResult (*vkCreateImage)(VkDevice, const VkImageCreateInfo*, const void*, VkImage*);
	void (*vkDestroyImage)(VkDevice, VkImage, const void*);
	void (*vkGetImageMemoryRequirements)(VkDevice, VkImage, VkMemoryRequirements*);
	void (*vkGetImageSubresourceLayout)(VkDevice, VkImage, const VkImageSubresource*, VkSubresourceLayout*);
	VkResult (*vkAllocateMemory)(VkDevice, const VkMemoryAllocateInfo*, const void*, VkDeviceMemory*);
	void (*vkFreeMemory)(VkDevice, VkDeviceMemory, const void*);
	VkResult (*vkBindImageMemory)(VkDevice, VkImage, VkDeviceMemory, VkDeviceSize);
	VkResult (*vkGetMemoryFdKHR)(VkDevice, const VkMemoryGetFdInfoKHR*, int*);
	VkResult (*vkCreateSemaphore)(VkDevice, const VkSemaphoreCreateInfo*, const void*, VkSemaphore*);
	void (*vkDestroySemaphore)(VkDevice, VkSemaphore, const void*);
	VkResult (*vkGetSemaphoreFdKHR)(VkDevice, const VkSemaphoreGetFdInfoKHR*, int*);
	VkResult (*vkCreateCommandPool)(VkDevice, const VkCommandPoolCreateInfo*, const void*, VkCommandPool*);
	void (*vkDestroyCommandPool)(VkDevice, VkCommandPool, const void*);
	VkResult (*vkAllocateCommandBuffers)(VkDevice, const VkCommandBufferAllocateInfo*, VkCommandBuffer*);
	VkResult (*vkResetCommandBuffer)(VkCommandBuffer, VkFlags);
	VkResult (*vkBeginCommandBuffer)(VkCommandBuffer, const VkCommandBufferBeginInfo*);
	VkResult (*vkEndCommandBuffer)(VkCommandBuffer);
	void (*vkCmdPipelineBarrier)(VkCommandBuffer, VkFlags, VkFlags, VkFlags, uint32_t, const void*, uint32_t, const void*, uint32_t, const VkImageMemoryBarrier*);
	void (*vkCmdCopyImage)(VkCommandBuffer, VkImage, uint32_t, VkImage, uint32_t, uint32_t, const VkImageCopy*);
	VkResult (*vkCreateFence)(VkDevice, const VkFenceCreateInfo*, const void*, VkFence*);
	void (*vkDestroyFence)(VkDevice, VkFence, const void*);
	VkResult (*vkWaitForFences)(VkDevice, uint32_t, const VkFence*, VkBool32, uint64_t);
	VkResult (*vkResetFences)(VkDevice, uint32_t, const VkFence*);
	VkResult (*vkQueueSubmit)(VkQueue, uint32_t, const VkSubmitInfo*, VkFence);
	VkResult (*vkQueueWaitIdle)(VkQueue);
	VkResult (*vkDeviceWaitIdle)(VkDevice);

	VkInstance instance;
	VkPhysicalDevice gpu;
	VkDevice device;
	VkQueue queue;
	uint32_t queue_family;
	VkPhysicalDeviceMemoryProperties mem_props;
	VkCommandPool cmd_pool;

	const struct lr_vk_negotiation* neg;
	struct lr_vk_interface iface;

	pthread_mutex_t queue_mu;
	bool mu_inited;

	VKSlot slots[VK_RING_SIZE];
	int core_img_slot[VK_RING_SIZE]; // last DMA-BUF slot that read core's sync_index image
	unsigned slot_w, slot_h;
	uint32_t slot_fmt;
	uint32_t sync_index;
	int prev_slot;
	int lag_frames; // 1 = 1-frame GPU overlap (default), 0 = wait immediately
	bool has_presented;

	// Pending frame set by core via set_image / set_command_buffers
	bool has_pending_image;
	struct lr_vulkan_image pending_image;
	uint32_t num_wait_sems;
	VkSemaphore wait_sems[VK_MAX_WAIT_SEMS];
	uint32_t num_core_cmds;
	VkCommandBuffer core_cmds[VK_MAX_CORE_CMDS];
	VkSemaphore signal_sem;
} vkb;

static int find_mem_type(uint32_t bits, VkFlags req) {
	for (uint32_t i = 0; i < vkb.mem_props.memoryTypeCount; i++) {
		if ((bits & (1u << i)) && (vkb.mem_props.memoryTypes[i].propertyFlags & req) == req)
			return (int)i;
	}
	return -1;
}

static unsigned vk_format_to_drm(uint32_t vk_fmt) {
	switch (vk_fmt) {
	case VK_FORMAT_B8G8R8A8_UNORM:
	case VK_FORMAT_B8G8R8A8_SRGB:
		return DRM_FORMAT_ARGB8888;
	case VK_FORMAT_R8G8B8A8_UNORM:
	case VK_FORMAT_R8G8B8A8_SRGB:
	default:
		return DRM_FORMAT_ABGR8888;
	}
}

static uint32_t normalize_vk_format(uint32_t vk_fmt) {
	switch (vk_fmt) {
	case VK_FORMAT_B8G8R8A8_UNORM:
	case VK_FORMAT_B8G8R8A8_SRGB:
		return VK_FORMAT_B8G8R8A8_UNORM;
	default:
		return VK_FORMAT_R8G8B8A8_UNORM;
	}
}

// --- libretro_vulkan callbacks ---
static void lr_set_image(void* handle, const struct lr_vulkan_image* image,
						 uint32_t num_semaphores, const VkSemaphore* semaphores,
						 uint32_t src_queue_family) {
	(void)handle;
	(void)src_queue_family;
	if (!image) {
		vkb.has_pending_image = false;
		vkb.num_wait_sems = 0;
		return;
	}
	vkb.pending_image = *image;
	vkb.has_pending_image = true;
	vkb.num_wait_sems = num_semaphores > VK_MAX_WAIT_SEMS ? VK_MAX_WAIT_SEMS : num_semaphores;
	for (uint32_t i = 0; i < vkb.num_wait_sems; i++)
		vkb.wait_sems[i] = semaphores[i];
}

static uint32_t lr_get_sync_index(void* handle) {
	(void)handle;
	return vkb.sync_index;
}

static uint32_t lr_get_sync_index_mask(void* handle) {
	(void)handle;
	return (1u << VK_RING_SIZE) - 1u;
}

static void lr_set_command_buffers(void* handle, uint32_t num_cmd, const VkCommandBuffer* cmd) {
	(void)handle;
	vkb.num_core_cmds = num_cmd > VK_MAX_CORE_CMDS ? VK_MAX_CORE_CMDS : num_cmd;
	for (uint32_t i = 0; i < vkb.num_core_cmds; i++)
		vkb.core_cmds[i] = cmd[i];
}

static void wait_slot(uint32_t idx) {
	if (idx >= VK_RING_SIZE)
		return;
	VKSlot* s = &vkb.slots[idx];
	if (s->fence_mu_inited)
		pthread_mutex_lock(&s->fence_mu);
	if (s->in_flight && s->fence && vkb.device && vkb.vkWaitForFences) {
		vkb.vkWaitForFences(vkb.device, 1, &s->fence, 1, UINT64_MAX);
		s->in_flight = false;
	}
	if (s->fence_mu_inited)
		pthread_mutex_unlock(&s->fence_mu);
}

static void lr_wait_sync_index(void* handle) {
	(void)handle;
	int sidx = vkb.core_img_slot[vkb.sync_index];
	if (sidx >= 0 && sidx < VK_RING_SIZE)
		wait_slot((uint32_t)sidx);
}

static void lr_lock_queue(void* handle) {
	(void)handle;
	pthread_mutex_lock(&vkb.queue_mu);
}

static void lr_unlock_queue(void* handle) {
	(void)handle;
	pthread_mutex_unlock(&vkb.queue_mu);
}

static void lr_set_signal_semaphore(void* handle, VkSemaphore sem) {
	(void)handle;
	vkb.signal_sem = sem;
}

// --- Slot allocation / teardown ---
static void destroy_slots(void) {
	if (!vkb.device)
		return;
	pthread_mutex_lock(&vkb.queue_mu);
	if (vkb.vkQueueWaitIdle && vkb.queue)
		vkb.vkQueueWaitIdle(vkb.queue);
	pthread_mutex_unlock(&vkb.queue_mu);

	PLAT_HWR_makeCurrent();
	PLAT_HWR_setExternalFrame(0, 0, 0, 0);
	for (int i = 0; i < VK_RING_SIZE; i++) {
		VKSlot* s = &vkb.slots[i];
		if (s->gl_tex || s->egl_image) {
			PLAT_HWR_destroyDmaBuf(s->gl_tex, s->egl_image);
			s->gl_tex = 0;
			s->egl_image = NULL;
		}
		if (s->sync_sem && vkb.vkDestroySemaphore) {
			vkb.vkDestroySemaphore(vkb.device, s->sync_sem, NULL);
			s->sync_sem = 0;
		}
		if (s->fence && vkb.vkDestroyFence) {
			vkb.vkDestroyFence(vkb.device, s->fence, NULL);
			s->fence = 0;
		}
		if (s->image && vkb.vkDestroyImage) {
			vkb.vkDestroyImage(vkb.device, s->image, NULL);
			s->image = 0;
		}
		if (s->memory && vkb.vkFreeMemory) {
			vkb.vkFreeMemory(vkb.device, s->memory, NULL);
			s->memory = 0;
		}
		s->inited = false;
		s->in_flight = false;
		vkb.core_img_slot[i] = -1;
	}
	vkb.slot_w = vkb.slot_h = 0;
	vkb.slot_fmt = 0;
	vkb.prev_slot = -1;
}

static bool alloc_slots(unsigned w, unsigned h, uint32_t fmt) {
	fmt = normalize_vk_format(fmt);
	if (vkb.slot_w == w && vkb.slot_h == h && vkb.slot_fmt == fmt)
		return true;

	destroy_slots();
	PLAT_HWR_makeCurrent();

	unsigned drm_fourcc = vk_format_to_drm(fmt);
	for (int i = 0; i < VK_RING_SIZE; i++) {
		VKSlot* s = &vkb.slots[i];

		VkExternalMemoryImageCreateInfo emi = {
			.sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO,
			.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT,
		};
		VkImageCreateInfo ici = {
			.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
			.pNext = &emi,
			.imageType = VK_IMAGE_TYPE_2D,
			.format = fmt,
			.extent = {w, h, 1},
			.mipLevels = 1,
			.arrayLayers = 1,
			.samples = 1,
			.tiling = VK_IMAGE_TILING_LINEAR,
			.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
			.sharingMode = VK_SHARING_MODE_EXCLUSIVE,
			.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
		};
		VkResult r = vkb.vkCreateImage(vkb.device, &ici, NULL, &s->image);
		if (r != VK_SUCCESS) {
			printf("[VK] vkCreateImage(%ux%u fmt=%u) failed: %d\n", w, h, fmt, r);
			fflush(stdout);
			destroy_slots();
			return false;
		}

		VkMemoryRequirements req;
		vkb.vkGetImageMemoryRequirements(vkb.device, s->image, &req);
		int mtype = find_mem_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
		if (mtype < 0)
			mtype = find_mem_type(req.memoryTypeBits, 0);
		if (mtype < 0) {
			printf("[VK] no suitable memory type for DMA-BUF image\n");
			fflush(stdout);
			destroy_slots();
			return false;
		}

		VkMemoryDedicatedAllocateInfo dai = {
			.sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO,
			.image = s->image,
		};
		VkExportMemoryAllocateInfo emai = {
			.sType = VK_STRUCTURE_TYPE_EXPORT_MEMORY_ALLOCATE_INFO,
			.pNext = &dai,
			.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT,
		};
		VkMemoryAllocateInfo mai = {
			.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
			.pNext = &emai,
			.allocationSize = req.size,
			.memoryTypeIndex = (uint32_t)mtype,
		};
		r = vkb.vkAllocateMemory(vkb.device, &mai, NULL, &s->memory);
		if (r != VK_SUCCESS) {
			printf("[VK] vkAllocateMemory(DMA-BUF) failed: %d\n", r);
			fflush(stdout);
			destroy_slots();
			return false;
		}
		r = vkb.vkBindImageMemory(vkb.device, s->image, s->memory, 0);
		if (r != VK_SUCCESS) {
			printf("[VK] vkBindImageMemory failed: %d\n", r);
			fflush(stdout);
			destroy_slots();
			return false;
		}

		VkImageSubresource sub = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0};
		VkSubresourceLayout lay = {0};
		vkb.vkGetImageSubresourceLayout(vkb.device, s->image, &sub, &lay);

		int fd = -1;
		VkMemoryGetFdInfoKHR gfi = {
			.sType = VK_STRUCTURE_TYPE_MEMORY_GET_FD_INFO_KHR,
			.memory = s->memory,
			.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT,
		};
		r = vkb.vkGetMemoryFdKHR(vkb.device, &gfi, &fd);
		if (r != VK_SUCCESS || fd < 0) {
			printf("[VK] vkGetMemoryFdKHR failed: %d\n", r);
			fflush(stdout);
			destroy_slots();
			return false;
		}

		s->gl_tex = PLAT_HWR_importDmaBuf(fd, w, h, drm_fourcc,
										  (unsigned)lay.offset, (unsigned)lay.rowPitch,
										  &s->egl_image);
		close(fd);
		if (!s->gl_tex) {
			printf("[VK] PLAT_HWR_importDmaBuf(%ux%u pitch=%llu) failed\n",
				   w, h, (unsigned long long)lay.rowPitch);
			fflush(stdout);
			destroy_slots();
			return false;
		}

		VkFenceCreateInfo fci = {
			.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO,
			.flags = VK_FENCE_CREATE_SIGNALED_BIT,
		};
		r = vkb.vkCreateFence(vkb.device, &fci, NULL, &s->fence);
		if (r != VK_SUCCESS) {
			destroy_slots();
			return false;
		}
		if (vkb.use_sync_fd && vkb.vkCreateSemaphore) {
			VkExportSemaphoreCreateInfo esci = {
				.sType = VK_STRUCTURE_TYPE_EXPORT_SEMAPHORE_CREATE_INFO,
				.handleTypes = VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_SYNC_FD_BIT,
			};
			VkSemaphoreCreateInfo sci = {
				.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,
				.pNext = &esci,
			};
			if (vkb.vkCreateSemaphore(vkb.device, &sci, NULL, &s->sync_sem) != VK_SUCCESS) {
				s->sync_sem = 0;
				vkb.use_sync_fd = false;
			}
		}
		if (!s->fence_mu_inited) {
			pthread_mutex_init(&s->fence_mu, NULL);
			s->fence_mu_inited = true;
		}
		s->inited = false;
		s->in_flight = false;
		vkb.core_img_slot[i] = -1;
	}

	vkb.slot_w = w;
	vkb.slot_h = h;
	vkb.slot_fmt = fmt;
	vkb.prev_slot = -1;
	printf("[VK] allocated %d DMA-BUF slots %ux%u (vk_fmt=%u, lag=%d, thread=%d, sync_fd=%d)\n",
		   VK_RING_SIZE, w, h, fmt, vkb.lag_frames, VKBridge_threadEnabled() ? 1 : 0,
		   vkb.use_sync_fd ? 1 : 0);
	fflush(stdout);
	return true;
}

// --- Public API ---
bool VKBridge_enabled(void) {
	const char* v = getenv("NX_HWR_VULKAN");
	return v != NULL && strcmp(v, "1") == 0;
}

bool VKBridge_threadEnabled(void) {
	const char* v = getenv("NX_VK_THREAD");
	if (v && strcmp(v, "0") == 0)
		return false;
	return true;
}

bool VKBridge_needsResize(unsigned w, unsigned h) {
	if (!vkb.active || !vkb.has_pending_image || w == 0 || h == 0)
		return false;
	uint32_t fmt = normalize_vk_format(vkb.pending_image.create_info.format);
	return vkb.slot_w != w || vkb.slot_h != h || vkb.slot_fmt != fmt;
}

void VKBridge_waitSlot(int slot) {
	if (slot >= 0 && slot < VK_RING_SIZE)
		wait_slot((uint32_t)slot);
}

bool VKBridge_active(void) {
	return vkb.active;
}

void VKBridge_setNegotiation(const void* iface) {
	const struct lr_vk_negotiation* n = (const struct lr_vk_negotiation*)iface;
	if (!n || n->interface_type != LR_VK_NEG_TYPE)
		return;
	vkb.neg = n;
	printf("[VK] negotiation interface registered (v%u, create_device=%p)\n",
		   n->interface_version, (void*)n->create_device);
	fflush(stdout);
}

const void* VKBridge_getInterface(void) {
	return vkb.active ? &vkb.iface : NULL;
}

bool VKBridge_init(void) {
	if (vkb.active)
		return true;

	if (!vkb.mu_inited) {
		pthread_mutex_init(&vkb.queue_mu, NULL);
		vkb.mu_inited = true;
	}

	const char* lag_env = getenv("NX_VK_LAG");
	vkb.lag_frames = (lag_env && strcmp(lag_env, "0") == 0) ? 0 : 1;

	const char* vk_libs[] = {"libvulkan.so.1", "libvulkan.so", "libmali.so.0", "libmali.so", NULL};
	for (int i = 0; vk_libs[i]; i++) {
		void* lib = dlopen(vk_libs[i], RTLD_NOW);
		if (!lib)
			continue;
		PFN_vkGetInstanceProcAddr p = (PFN_vkGetInstanceProcAddr)dlsym(lib, "vkGetInstanceProcAddr");
		if (!p)
			p = (PFN_vkGetInstanceProcAddr)dlsym(lib, "vk_icdGetInstanceProcAddr");
		if (p) {
			vkb.lib = lib;
			vkb.gipa = p;
			printf("[VK] loaded %s\n", vk_libs[i]);
			fflush(stdout);
			break;
		}
		dlclose(lib);
	}
	if (!vkb.lib || !vkb.gipa) {
		printf("[VK] no Vulkan loader/ICD found\n");
		fflush(stdout);
		return false;
	}

	vkb.vkEnumerateInstanceExtensionProperties =
		(void*)vkb.gipa(NULL, "vkEnumerateInstanceExtensionProperties");
	vkb.vkCreateInstance = (void*)vkb.gipa(NULL, "vkCreateInstance");
	if (!vkb.vkCreateInstance)
		return false;

	VkApplicationInfo default_app = {
		.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
		.pApplicationName = "minarch",
		.pEngineName = "minarch",
		.apiVersion = VK_MAKE_VERSION(1, 1, 0),
	};
	const VkApplicationInfo* app = &default_app;
	if (vkb.neg && vkb.neg->get_application_info) {
		const VkApplicationInfo* core_app = vkb.neg->get_application_info();
		if (core_app)
			app = core_app;
	}
	// Bump to Vulkan 1.1 if the core asked for 1.0 so external_memory_capabilities works seamlessly.
	VkApplicationInfo app_copy = *app;
	if (app_copy.apiVersion < VK_MAKE_VERSION(1, 1, 0))
		app_copy.apiVersion = VK_MAKE_VERSION(1, 1, 0);

	const char* inst_exts[2];
	uint32_t inst_ext_n = 0;
	if (vkb.vkEnumerateInstanceExtensionProperties) {
		uint32_t n = 0;
		vkb.vkEnumerateInstanceExtensionProperties(NULL, &n, NULL);
		VkExtensionProperties* all = n ? calloc(n, sizeof(*all)) : NULL;
		if (all) {
			vkb.vkEnumerateInstanceExtensionProperties(NULL, &n, all);
			for (uint32_t i = 0; i < n; i++) {
				if (strcmp(all[i].extensionName, "VK_KHR_get_physical_device_properties2") == 0)
					inst_exts[inst_ext_n++] = "VK_KHR_get_physical_device_properties2";
				else if (strcmp(all[i].extensionName, "VK_KHR_external_memory_capabilities") == 0)
					inst_exts[inst_ext_n++] = "VK_KHR_external_memory_capabilities";
			}
			free(all);
		}
	}

	VkInstanceCreateInfo ici = {
		.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
		.pApplicationInfo = &app_copy,
		.enabledExtensionCount = inst_ext_n,
		.ppEnabledExtensionNames = inst_exts,
	};
	VkResult r = vkb.vkCreateInstance(&ici, NULL, &vkb.instance);
	if (r != VK_SUCCESS) {
		printf("[VK] vkCreateInstance failed: %d\n", r);
		fflush(stdout);
		return false;
	}

	vkb.vkDestroyInstance = (void*)vkb.gipa(vkb.instance, "vkDestroyInstance");
	vkb.vkEnumeratePhysicalDevices = (void*)vkb.gipa(vkb.instance, "vkEnumeratePhysicalDevices");
	vkb.vkEnumerateDeviceExtensionProperties =
		(void*)vkb.gipa(vkb.instance, "vkEnumerateDeviceExtensionProperties");
	vkb.vkGetPhysicalDeviceMemoryProperties =
		(void*)vkb.gipa(vkb.instance, "vkGetPhysicalDeviceMemoryProperties");
	vkb.vkGetPhysicalDeviceQueueFamilyProperties =
		(void*)vkb.gipa(vkb.instance, "vkGetPhysicalDeviceQueueFamilyProperties");
	vkb.vkCreateDevice = (void*)vkb.gipa(vkb.instance, "vkCreateDevice");
	vkb.gdpa = (PFN_vkGetDeviceProcAddr)vkb.gipa(vkb.instance, "vkGetDeviceProcAddr");

	uint32_t pdev_n = 1;
	r = vkb.vkEnumeratePhysicalDevices(vkb.instance, &pdev_n, &vkb.gpu);
	if (r != VK_SUCCESS || !vkb.gpu) {
		printf("[VK] no Vulkan physical device (%d)\n", r);
		fflush(stdout);
		VKBridge_shutdown();
		return false;
	}

	const char* req_dexts[8];
	unsigned req_dexts_n = 0;
	req_dexts[req_dexts_n++] = "VK_KHR_external_memory";
	req_dexts[req_dexts_n++] = "VK_KHR_external_memory_fd";
	req_dexts[req_dexts_n++] = "VK_EXT_external_memory_dma_buf";
	req_dexts[req_dexts_n++] = "VK_KHR_dedicated_allocation";

	bool has_vk_sem_fd = false;
	bool has_vk_sem_ext = false;
	if (vkb.vkEnumerateDeviceExtensionProperties) {
		uint32_t dn = 0;
		vkb.vkEnumerateDeviceExtensionProperties(vkb.gpu, NULL, &dn, NULL);
		VkExtensionProperties* dexts = dn ? calloc(dn, sizeof(*dexts)) : NULL;
		if (dexts) {
			vkb.vkEnumerateDeviceExtensionProperties(vkb.gpu, NULL, &dn, dexts);
			for (uint32_t i = 0; i < dn; i++) {
				if (strcmp(dexts[i].extensionName, "VK_KHR_external_semaphore_fd") == 0)
					has_vk_sem_fd = true;
				else if (strcmp(dexts[i].extensionName, "VK_KHR_external_semaphore") == 0)
					has_vk_sem_ext = true;
			}
			free(dexts);
		}
	}
	if (has_vk_sem_ext)
		req_dexts[req_dexts_n++] = "VK_KHR_external_semaphore";
	if (has_vk_sem_fd)
		req_dexts[req_dexts_n++] = "VK_KHR_external_semaphore_fd";

	bool created_by_core = false;
	if (vkb.neg && vkb.neg->create_device) {
		struct lr_vulkan_context ctx = {0};
		if (vkb.neg->create_device(&ctx, vkb.instance, vkb.gpu, 0, vkb.gipa,
								   req_dexts, req_dexts_n, NULL, 0, NULL)) {
			vkb.gpu = ctx.gpu;
			vkb.device = ctx.device;
			vkb.queue = ctx.queue;
			vkb.queue_family = ctx.queue_family_index;
			created_by_core = true;
			printf("[VK] core created device=%p queue=%p qfam=%u\n",
				   (void*)vkb.device, (void*)vkb.queue, vkb.queue_family);
			fflush(stdout);
		}
	}

	if (!created_by_core) {
		uint32_t qn = 0;
		vkb.vkGetPhysicalDeviceQueueFamilyProperties(vkb.gpu, &qn, NULL);
		VkQueueFamilyProperties* qprops = calloc(qn, sizeof(*qprops));
		vkb.vkGetPhysicalDeviceQueueFamilyProperties(vkb.gpu, &qn, qprops);
		vkb.queue_family = 0;
		for (uint32_t i = 0; i < qn; i++) {
			if (qprops[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) {
				vkb.queue_family = i;
				break;
			}
		}
		free(qprops);

		float prio = 1.0f;
		VkDeviceQueueCreateInfo qci = {
			.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
			.queueFamilyIndex = vkb.queue_family,
			.queueCount = 1,
			.pQueuePriorities = &prio,
		};
		VkDeviceCreateInfo dci = {
			.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
			.queueCreateInfoCount = 1,
			.pQueueCreateInfos = &qci,
			.enabledExtensionCount = req_dexts_n,
			.ppEnabledExtensionNames = req_dexts,
		};
		r = vkb.vkCreateDevice(vkb.gpu, &dci, NULL, &vkb.device);
		if (r != VK_SUCCESS) {
			printf("[VK] vkCreateDevice failed: %d\n", r);
			fflush(stdout);
			VKBridge_shutdown();
			return false;
		}
		vkb.vkGetDeviceQueue = (void*)vkb.gdpa(vkb.device, "vkGetDeviceQueue");
		vkb.vkGetDeviceQueue(vkb.device, vkb.queue_family, 0, &vkb.queue);
	}

	vkb.device_alive = true;
	vkb.vkGetPhysicalDeviceMemoryProperties(vkb.gpu, &vkb.mem_props);

	// Resolve device functions
	vkb.vkDestroyDevice = (void*)vkb.gdpa(vkb.device, "vkDestroyDevice");
	vkb.vkCreateImage = (void*)vkb.gdpa(vkb.device, "vkCreateImage");
	vkb.vkDestroyImage = (void*)vkb.gdpa(vkb.device, "vkDestroyImage");
	vkb.vkGetImageMemoryRequirements = (void*)vkb.gdpa(vkb.device, "vkGetImageMemoryRequirements");
	vkb.vkGetImageSubresourceLayout = (void*)vkb.gdpa(vkb.device, "vkGetImageSubresourceLayout");
	vkb.vkAllocateMemory = (void*)vkb.gdpa(vkb.device, "vkAllocateMemory");
	vkb.vkFreeMemory = (void*)vkb.gdpa(vkb.device, "vkFreeMemory");
	vkb.vkBindImageMemory = (void*)vkb.gdpa(vkb.device, "vkBindImageMemory");
	vkb.vkGetMemoryFdKHR = (void*)vkb.gdpa(vkb.device, "vkGetMemoryFdKHR");
	vkb.vkCreateSemaphore = (void*)vkb.gdpa(vkb.device, "vkCreateSemaphore");
	vkb.vkDestroySemaphore = (void*)vkb.gdpa(vkb.device, "vkDestroySemaphore");
	vkb.vkGetSemaphoreFdKHR = (void*)vkb.gdpa(vkb.device, "vkGetSemaphoreFdKHR");
	vkb.vkCreateCommandPool = (void*)vkb.gdpa(vkb.device, "vkCreateCommandPool");
	vkb.vkDestroyCommandPool = (void*)vkb.gdpa(vkb.device, "vkDestroyCommandPool");
	vkb.vkAllocateCommandBuffers = (void*)vkb.gdpa(vkb.device, "vkAllocateCommandBuffers");
	vkb.vkResetCommandBuffer = (void*)vkb.gdpa(vkb.device, "vkResetCommandBuffer");
	vkb.vkBeginCommandBuffer = (void*)vkb.gdpa(vkb.device, "vkBeginCommandBuffer");
	vkb.vkEndCommandBuffer = (void*)vkb.gdpa(vkb.device, "vkEndCommandBuffer");
	vkb.vkCmdPipelineBarrier = (void*)vkb.gdpa(vkb.device, "vkCmdPipelineBarrier");
	vkb.vkCmdCopyImage = (void*)vkb.gdpa(vkb.device, "vkCmdCopyImage");
	vkb.vkCreateFence = (void*)vkb.gdpa(vkb.device, "vkCreateFence");
	vkb.vkDestroyFence = (void*)vkb.gdpa(vkb.device, "vkDestroyFence");
	vkb.vkWaitForFences = (void*)vkb.gdpa(vkb.device, "vkWaitForFences");
	vkb.vkResetFences = (void*)vkb.gdpa(vkb.device, "vkResetFences");
	vkb.vkQueueSubmit = (void*)vkb.gdpa(vkb.device, "vkQueueSubmit");
	vkb.vkQueueWaitIdle = (void*)vkb.gdpa(vkb.device, "vkQueueWaitIdle");
	vkb.vkDeviceWaitIdle = (void*)vkb.gdpa(vkb.device, "vkDeviceWaitIdle");

	if (!vkb.vkGetMemoryFdKHR) {
		printf("[VK] vkGetMemoryFdKHR unavailable on device\n");
		fflush(stdout);
		VKBridge_shutdown();
		return false;
	}

	VkCommandPoolCreateInfo cpci = {
		.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
		.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
		.queueFamilyIndex = vkb.queue_family,
	};
	r = vkb.vkCreateCommandPool(vkb.device, &cpci, NULL, &vkb.cmd_pool);
	if (r != VK_SUCCESS) {
		printf("[VK] vkCreateCommandPool failed: %d\n", r);
		fflush(stdout);
		VKBridge_shutdown();
		return false;
	}

	VkCommandBuffer cmds[VK_RING_SIZE] = {0};
	VkCommandBufferAllocateInfo cbai = {
		.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
		.commandPool = vkb.cmd_pool,
		.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
		.commandBufferCount = VK_RING_SIZE,
	};
	r = vkb.vkAllocateCommandBuffers(vkb.device, &cbai, cmds);
	if (r != VK_SUCCESS) {
		VKBridge_shutdown();
		return false;
	}
	for (int i = 0; i < VK_RING_SIZE; i++) {
		vkb.slots[i].cmd = cmds[i];
		vkb.core_img_slot[i] = -1;
	}

	vkb.iface.interface_type = LR_VK_IFACE_TYPE;
	vkb.iface.interface_version = LR_VK_IFACE_VERSION;
	vkb.iface.handle = &vkb;
	vkb.iface.instance = vkb.instance;
	vkb.iface.gpu = vkb.gpu;
	vkb.iface.device = vkb.device;
	vkb.iface.get_device_proc_addr = vkb.gdpa;
	vkb.iface.get_instance_proc_addr = vkb.gipa;
	vkb.iface.queue = vkb.queue;
	vkb.iface.queue_index = vkb.queue_family;
	vkb.iface.set_image = lr_set_image;
	vkb.iface.get_sync_index = lr_get_sync_index;
	vkb.iface.get_sync_index_mask = lr_get_sync_index_mask;
	vkb.iface.set_command_buffers = lr_set_command_buffers;
	vkb.iface.wait_sync_index = lr_wait_sync_index;
	vkb.iface.lock_queue = lr_lock_queue;
	vkb.iface.unlock_queue = lr_unlock_queue;
	vkb.iface.set_signal_semaphore = lr_set_signal_semaphore;

	const char* sync_fd_env = getenv("NX_VK_SYNC_FD");
	bool sync_fd_allowed = !(sync_fd_env && strcmp(sync_fd_env, "0") == 0);
	vkb.use_sync_fd = sync_fd_allowed && has_vk_sem_fd &&
					  vkb.vkCreateSemaphore != NULL && vkb.vkGetSemaphoreFdKHR != NULL &&
					  PLAT_HWR_hasNativeFenceSync() != 0;

	vkb.sync_index = 0;
	vkb.prev_slot = -1;
	vkb.has_presented = false;
	vkb.has_pending_image = false;
	vkb.active = true;
	return true;
}

static bool submit_copy_to_slot(uint32_t slot, unsigned w, unsigned h, int* out_sync_fd) {
	if (out_sync_fd)
		*out_sync_fd = -1;
	VkImage src_img = vkb.pending_image.create_info.image;
	uint32_t src_fmt = vkb.pending_image.create_info.format;
	uint32_t src_layout = vkb.pending_image.image_layout;

	if (!alloc_slots(w, h, src_fmt))
		return false;

	VKSlot* s = &vkb.slots[slot];
	wait_slot(slot);

	vkb.vkResetCommandBuffer(s->cmd, 0);
	VkCommandBufferBeginInfo cbbi = {
		.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
		.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
	};
	vkb.vkBeginCommandBuffer(s->cmd, &cbbi);

	VkImageSubresourceRange range = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
	VkImageMemoryBarrier pre[2] = {
		{
			.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
			.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT,
			.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT,
			.oldLayout = src_layout,
			.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
			.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
			.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
			.image = src_img,
			.subresourceRange = range,
		},
		{
			.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
			.srcAccessMask = 0,
			.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
			.oldLayout = s->inited ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_UNDEFINED,
			.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
			.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
			.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
			.image = s->image,
			.subresourceRange = range,
		},
	};
	vkb.vkCmdPipelineBarrier(s->cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
							 VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 2, pre);

	VkImageCopy region = {
		.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
		.srcOffset = {0, 0, 0},
		.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
		.dstOffset = {0, 0, 0},
		.extent = {w, h, 1},
	};
	vkb.vkCmdCopyImage(s->cmd, src_img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
					   s->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);

	VkImageMemoryBarrier post[2] = {
		{
			.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
			.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT,
			.dstAccessMask = VK_ACCESS_SHADER_READ_BIT,
			.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
			.newLayout = src_layout,
			.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
			.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
			.image = src_img,
			.subresourceRange = range,
		},
		{
			.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
			.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
			.dstAccessMask = 0,
			.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
			.newLayout = VK_IMAGE_LAYOUT_GENERAL,
			.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
			.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
			.image = s->image,
			.subresourceRange = range,
		},
	};
	vkb.vkCmdPipelineBarrier(s->cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
							 VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, NULL, 0, NULL, 2, post);
	vkb.vkEndCommandBuffer(s->cmd);
	s->inited = true;

	VkCommandBuffer submit_cmds[VK_MAX_CORE_CMDS + 1];
	uint32_t submit_cnt = 0;
	for (uint32_t i = 0; i < vkb.num_core_cmds; i++)
		submit_cmds[submit_cnt++] = vkb.core_cmds[i];
	submit_cmds[submit_cnt++] = s->cmd;

	VkFlags wait_stages[VK_MAX_WAIT_SEMS];
	for (uint32_t i = 0; i < vkb.num_wait_sems; i++)
		wait_stages[i] = VK_PIPELINE_STAGE_TRANSFER_BIT;

	VkSemaphore signal_sems[2];
	uint32_t signal_cnt = 0;
	if (vkb.signal_sem)
		signal_sems[signal_cnt++] = vkb.signal_sem;
	bool export_sync = vkb.use_sync_fd && out_sync_fd != NULL && s->sync_sem != 0 && vkb.vkGetSemaphoreFdKHR != NULL;
	if (export_sync)
		signal_sems[signal_cnt++] = s->sync_sem;

	VkSubmitInfo si = {
		.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
		.waitSemaphoreCount = vkb.num_wait_sems,
		.pWaitSemaphores = vkb.num_wait_sems ? vkb.wait_sems : NULL,
		.pWaitDstStageMask = vkb.num_wait_sems ? wait_stages : NULL,
		.commandBufferCount = submit_cnt,
		.pCommandBuffers = submit_cmds,
		.signalSemaphoreCount = signal_cnt,
		.pSignalSemaphores = signal_cnt ? signal_sems : NULL,
	};

	if (s->fence_mu_inited)
		pthread_mutex_lock(&s->fence_mu);
	pthread_mutex_lock(&vkb.queue_mu);
	vkb.vkResetFences(vkb.device, 1, &s->fence);
	VkResult r = vkb.vkQueueSubmit(vkb.queue, 1, &si, s->fence);
	s->in_flight = (r == VK_SUCCESS);
	if (r == VK_SUCCESS && export_sync) {
		int sfd = -1;
		VkSemaphoreGetFdInfoKHR sgfi = {
			.sType = VK_STRUCTURE_TYPE_SEMAPHORE_GET_FD_INFO_KHR,
			.semaphore = s->sync_sem,
			.handleType = VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_SYNC_FD_BIT,
		};
		if (vkb.vkGetSemaphoreFdKHR(vkb.device, &sgfi, &sfd) == VK_SUCCESS && sfd >= 0)
			*out_sync_fd = sfd;
	}
	pthread_mutex_unlock(&vkb.queue_mu);
	if (s->fence_mu_inited)
		pthread_mutex_unlock(&s->fence_mu);

	vkb.num_wait_sems = 0;
	vkb.num_core_cmds = 0;
	vkb.signal_sem = 0;
	vkb.has_pending_image = false;

	if (r != VK_SUCCESS)
		return false;

	vkb.core_img_slot[vkb.sync_index] = (int)slot;
	vkb.sync_index = (vkb.sync_index + 1u) % VK_RING_SIZE;
	return true;
}

bool VKBridge_submitFrame(unsigned w, unsigned h) {
	if (!vkb.active)
		return false;
	if (!vkb.has_pending_image || !vkb.pending_image.create_info.image || w == 0 || h == 0)
		return vkb.has_presented;

	uint32_t cur = vkb.sync_index;
	if (!submit_copy_to_slot(cur, w, h, NULL))
		return false;

	int show_slot = (int)cur;
	if (vkb.lag_frames > 0 && vkb.prev_slot >= 0) {
		show_slot = vkb.prev_slot;
		wait_slot((uint32_t)show_slot);
	} else {
		wait_slot(cur);
	}
	vkb.prev_slot = (int)cur;

	PLAT_HWR_makeCurrent();
	PLAT_HWR_setExternalFrame(vkb.slots[show_slot].gl_tex, w, h, 0);
	vkb.has_presented = true;
	return true;
}

bool VKBridge_submitAsync(unsigned w, unsigned h, int busy_slot, int pending_slot,
						  int* out_slot, unsigned* out_gl_tex, int* out_sync_fd) {
	if (out_sync_fd)
		*out_sync_fd = -1;
	if (!vkb.active)
		return false;
	if (!vkb.has_pending_image || !vkb.pending_image.create_info.image || w == 0 || h == 0)
		return false;

	// Pick a DMA-BUF slot that is neither currently displayed nor queued for display,
	// rotating past the previous slot so we don't immediately reuse a slot GLES
	// just passed to eglSwapBuffers().
	uint32_t start = vkb.prev_slot >= 0 ? ((uint32_t)vkb.prev_slot + 1u) % VK_RING_SIZE : 0u;
	uint32_t slot = start;
	for (uint32_t i = 0; i < VK_RING_SIZE; i++) {
		uint32_t cand = (start + i) % VK_RING_SIZE;
		if ((int)cand != busy_slot && (int)cand != pending_slot) {
			slot = cand;
			break;
		}
	}

	if (!submit_copy_to_slot(slot, w, h, out_sync_fd))
		return false;

	vkb.prev_slot = (int)slot;
	vkb.has_presented = true;
	if (out_slot)
		*out_slot = (int)slot;
	if (out_gl_tex)
		*out_gl_tex = vkb.slots[slot].gl_tex;
	return true;
}

void VKBridge_destroyResources(void) {
	if (!vkb.active)
		return;
	destroy_slots();
	if (vkb.cmd_pool && vkb.vkDestroyCommandPool) {
		vkb.vkDestroyCommandPool(vkb.device, vkb.cmd_pool, NULL);
		vkb.cmd_pool = 0;
	}
	vkb.active = false;
	vkb.has_presented = false;
	vkb.has_pending_image = false;
}

void VKBridge_shutdown(void) {
	VKBridge_destroyResources();
	if (vkb.neg && vkb.neg->destroy_device && vkb.device_alive)
		vkb.neg->destroy_device();
	if (vkb.device && vkb.vkDeviceWaitIdle)
		vkb.vkDeviceWaitIdle(vkb.device);
	if (vkb.device && vkb.vkDestroyDevice) {
		vkb.vkDestroyDevice(vkb.device, NULL);
		vkb.device = NULL;
	}
	vkb.device_alive = false;
	if (vkb.instance && vkb.vkDestroyInstance) {
		vkb.vkDestroyInstance(vkb.instance, NULL);
		vkb.instance = NULL;
	}
	if (vkb.lib) {
		dlclose(vkb.lib);
		vkb.lib = NULL;
	}
	vkb.neg = NULL;
}

void VKBridge_reset(void) {
	bool mu = vkb.mu_inited;
	pthread_mutex_t saved_mu = vkb.queue_mu;
	memset(&vkb, 0, sizeof(vkb));
	vkb.prev_slot = -1;
	vkb.mu_inited = mu;
	if (mu)
		vkb.queue_mu = saved_mu;
}
