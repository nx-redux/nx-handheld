#pragma once

// The Vulkan bridge's state, shared by ma_vulkan.c and ma_vulkan_slots.c only.

#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>

#include "ma_vulkan_abi.h"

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

typedef struct {
	bool active;
	bool device_alive;
	bool use_sync_fd;
	bool has_drm_modifier; // the device was asked for VK_EXT_image_drm_format_modifier
	bool import_slots;	   // the driver cannot export slot memory: it imports ours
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
	VkResult (*vkGetMemoryFdPropertiesKHR)(VkDevice, uint32_t, int, VkMemoryFdPropertiesKHR*);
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
	unsigned failed_copies; // copies of a frame into a slot that failed in a row

	// Pending frame set by core via set_image / set_command_buffers
	bool has_pending_image;
	struct lr_vulkan_image pending_image;
	uint32_t num_wait_sems;
	VkSemaphore wait_sems[VK_MAX_WAIT_SEMS];
	uint32_t num_core_cmds;
	VkCommandBuffer core_cmds[VK_MAX_CORE_CMDS];
	VkSemaphore signal_sem;
} VKBridgeState;

extern VKBridgeState vkb;
