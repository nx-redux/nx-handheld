#define _GNU_SOURCE
#include "ma_vulkan.h"
#include "ma_vulkan_internal.h"
#include "ma_vulkan_slots.h"

#include <dlfcn.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "hwr_plat.h"

VKBridgeState vkb = {0};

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

// NX_VK_FAIL=start makes the bridge refuse to start; NX_VK_FAIL=frames makes
// every copy of a frame fail. For seeing the two failure notices on a device
// where Vulkan works; nothing sets it.
enum { VK_FAIL_NONE,
	   VK_FAIL_START,
	   VK_FAIL_FRAMES };
static int forced_failure(void) {
	static int mode = -1;
	if (mode < 0) {
		const char* v = getenv("NX_VK_FAIL");
		mode = VK_FAIL_NONE;
		if (v && strcmp(v, "start") == 0)
			mode = VK_FAIL_START;
		else if (v && strcmp(v, "frames") == 0)
			mode = VK_FAIL_FRAMES;
	}
	return mode;
}

// Copy the core's frame into a slot. Failures are counted until a copy gets
// through: the slots are made here, on the first frame, so a device that cannot
// make them fails on every frame from the first (HWR_vulkanStalled).
static bool copy_frame(uint32_t slot, unsigned w, unsigned h, int* out_sync_fd) {
	if (forced_failure() != VK_FAIL_FRAMES && submit_copy_to_slot(slot, w, h, out_sync_fd)) {
		vkb.failed_copies = 0;
		return true;
	}
	vkb.failed_copies++;
	return false;
}

unsigned VKBridge_failedCopies(void) {
	return vkb.failed_copies;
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
	if (forced_failure() == VK_FAIL_START) {
		printf("[VK] NX_VK_FAIL=start: not starting\n");
		fflush(stdout);
		return false;
	}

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
	bool has_modifier = false;
	bool has_format_list = false;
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
				else if (strcmp(dexts[i].extensionName, "VK_EXT_image_drm_format_modifier") == 0)
					has_modifier = true;
				else if (strcmp(dexts[i].extensionName, "VK_KHR_image_format_list") == 0)
					has_format_list = true;
			}
			free(dexts);
		}
	}
	if (has_vk_sem_ext)
		req_dexts[req_dexts_n++] = "VK_KHR_external_semaphore";
	if (has_vk_sem_fd)
		req_dexts[req_dexts_n++] = "VK_KHR_external_semaphore_fd";
	// The modifier extension needs the format list one on Vulkan 1.1.
	vkb.has_drm_modifier = has_modifier && has_format_list;
	if (vkb.has_drm_modifier) {
		req_dexts[req_dexts_n++] = "VK_KHR_image_format_list";
		req_dexts[req_dexts_n++] = "VK_EXT_image_drm_format_modifier";
	}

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
	vkb.vkGetMemoryFdPropertiesKHR = (void*)vkb.gdpa(vkb.device, "vkGetMemoryFdPropertiesKHR");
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

bool VKBridge_submitFrame(unsigned w, unsigned h) {
	if (!vkb.active)
		return false;
	if (!vkb.has_pending_image || !vkb.pending_image.create_info.image || w == 0 || h == 0)
		return vkb.has_presented;

	uint32_t cur = vkb.sync_index;
	if (!copy_frame(cur, w, h, NULL))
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

	if (!copy_frame(slot, w, h, out_sync_fd))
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
	vkb.failed_copies = 0;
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
