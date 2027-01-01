// The Vulkan bridge's ring of DMA-BUF slots: allocation, teardown, and the copy of a core frame into one.

#include "ma_vulkan_slots.h"
#include "ma_vulkan.h"
#include "ma_vulkan_internal.h"

#include <fcntl.h>
#include <stdio.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include "hwr_plat.h"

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

uint32_t normalize_vk_format(uint32_t vk_fmt) {
	switch (vk_fmt) {
	case VK_FORMAT_B8G8R8A8_UNORM:
	case VK_FORMAT_B8G8R8A8_SRGB:
		return VK_FORMAT_B8G8R8A8_UNORM;
	default:
		return VK_FORMAT_R8G8B8A8_UNORM;
	}
}

void wait_slot(uint32_t idx) {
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

// --- Slot allocation / teardown ---
void destroy_slots(void) {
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

// A linear image on DMA-BUF memory. The PowerVR driver (tg5040) exports the
// memory it allocates. The Mali driver (tg5050) only imports DMA-BUFs, and only
// for an image that names its DRM format modifier: when it refuses the plain
// image, name the linear modifier and import memory from the kernel's heap.
static VkResult create_slot_image(unsigned w, unsigned h, uint32_t fmt, VkImage* image) {
	const uint64_t linear = DRM_FORMAT_MOD_LINEAR;
	VkExternalMemoryImageCreateInfo emi = {
		.sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO,
		.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT,
	};
	VkImageDrmFormatModifierListCreateInfoEXT mod = {
		.sType = VK_STRUCTURE_TYPE_IMAGE_DRM_FORMAT_MODIFIER_LIST_CREATE_INFO_EXT,
		.pNext = &emi,
		.drmFormatModifierCount = 1,
		.pDrmFormatModifiers = &linear,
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
	if (!vkb.import_slots) {
		VkResult r = vkb.vkCreateImage(vkb.device, &ici, NULL, image);
		if (r != VK_ERROR_INVALID_DRM_FORMAT_MODIFIER_PLANE_LAYOUT_EXT || !vkb.has_drm_modifier)
			return r;
		vkb.import_slots = true;
	}
	ici.pNext = &mod;
	ici.tiling = VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT;
	return vkb.vkCreateImage(vkb.device, &ici, NULL, image);
}

// linux/dma-heap.h, which the tg5040 sysroot does not have.
struct dma_heap_alloc {
	uint64_t len;
	uint32_t fd;
	uint32_t fd_flags;
	uint64_t heap_flags;
};
#define DMA_HEAP_ALLOC _IOWR('H', 0, struct dma_heap_alloc)

static int alloc_dma_heap(VkDeviceSize size) {
	int heap = open("/dev/dma_heap/system", O_RDONLY | O_CLOEXEC);
	if (heap < 0)
		return -1;
	struct dma_heap_alloc req = {.len = size, .fd_flags = O_RDWR | O_CLOEXEC};
	int r = ioctl(heap, DMA_HEAP_ALLOC, &req);
	close(heap);
	return r < 0 ? -1 : (int)req.fd;
}

// Give the slot's image its memory. Returns the memory's DMA-BUF, which the
// caller closes, or -1.
static int alloc_slot_memory(VKSlot* s) {
	VkMemoryRequirements req;
	vkb.vkGetImageMemoryRequirements(vkb.device, s->image, &req);

	VkMemoryDedicatedAllocateInfo dai = {
		.sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO,
		.image = s->image,
	};
	VkExportMemoryAllocateInfo emai = {
		.sType = VK_STRUCTURE_TYPE_EXPORT_MEMORY_ALLOCATE_INFO,
		.pNext = &dai,
		.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT,
	};
	VkImportMemoryFdInfoKHR imfi = {
		.sType = VK_STRUCTURE_TYPE_IMPORT_MEMORY_FD_INFO_KHR,
		.pNext = &dai,
		.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT,
		.fd = -1,
	};
	VkMemoryAllocateInfo mai = {
		.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
		.pNext = &emai,
		.allocationSize = req.size,
	};

	int fd = -1;
	if (vkb.import_slots) {
		VkMemoryFdPropertiesKHR props = {.sType = VK_STRUCTURE_TYPE_MEMORY_FD_PROPERTIES_KHR};
		fd = alloc_dma_heap(req.size);
		if (fd < 0 || !vkb.vkGetMemoryFdPropertiesKHR ||
			vkb.vkGetMemoryFdPropertiesKHR(vkb.device, imfi.handleType, fd, &props) != VK_SUCCESS) {
			printf("[VK] no DMA-BUF to import (%llu bytes, fd=%d)\n", (unsigned long long)req.size, fd);
			goto fail;
		}
		req.memoryTypeBits &= props.memoryTypeBits;
		mai.pNext = &imfi;
	}

	int mtype = find_mem_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
	if (mtype < 0)
		mtype = find_mem_type(req.memoryTypeBits, 0);
	if (mtype < 0) {
		printf("[VK] no suitable memory type for DMA-BUF image\n");
		goto fail;
	}
	mai.memoryTypeIndex = (uint32_t)mtype;

	if (vkb.import_slots) {
		imfi.fd = fcntl(fd, F_DUPFD_CLOEXEC, 0); // the driver owns this one once it is imported
		if (imfi.fd < 0) {
			printf("[VK] no file descriptor left for the DMA-BUF\n");
			goto fail;
		}
	}
	VkResult r = vkb.vkAllocateMemory(vkb.device, &mai, NULL, &s->memory);
	if (r != VK_SUCCESS) {
		printf("[VK] vkAllocateMemory(DMA-BUF) failed: %d\n", r);
		if (imfi.fd >= 0)
			close(imfi.fd);
		goto fail;
	}
	r = vkb.vkBindImageMemory(vkb.device, s->image, s->memory, 0);
	if (r != VK_SUCCESS) {
		printf("[VK] vkBindImageMemory failed: %d\n", r);
		goto fail;
	}
	if (!vkb.import_slots) {
		VkMemoryGetFdInfoKHR gfi = {
			.sType = VK_STRUCTURE_TYPE_MEMORY_GET_FD_INFO_KHR,
			.memory = s->memory,
			.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT,
		};
		r = vkb.vkGetMemoryFdKHR(vkb.device, &gfi, &fd);
		if (r != VK_SUCCESS || fd < 0) {
			printf("[VK] vkGetMemoryFdKHR failed: %d\n", r);
			goto fail;
		}
	}
	return fd;

fail:
	fflush(stdout);
	if (fd >= 0)
		close(fd);
	return -1;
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

		VkResult r = create_slot_image(w, h, fmt, &s->image);
		if (r != VK_SUCCESS) {
			printf("[VK] vkCreateImage(%ux%u fmt=%u) failed: %d\n", w, h, fmt, r);
			fflush(stdout);
			destroy_slots();
			return false;
		}

		int fd = alloc_slot_memory(s);
		if (fd < 0) {
			destroy_slots();
			return false;
		}

		VkImageSubresource sub = {
			vkb.import_slots ? VK_IMAGE_ASPECT_MEMORY_PLANE_0_BIT_EXT : VK_IMAGE_ASPECT_COLOR_BIT, 0, 0};
		VkSubresourceLayout lay = {0};
		vkb.vkGetImageSubresourceLayout(vkb.device, s->image, &sub, &lay);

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
	printf("[VK] allocated %d DMA-BUF slots %ux%u (vk_fmt=%u, lag=%d, thread=%d, sync_fd=%d, import=%d)\n",
		   VK_RING_SIZE, w, h, fmt, vkb.lag_frames, VKBridge_threadEnabled() ? 1 : 0,
		   vkb.use_sync_fd ? 1 : 0, vkb.import_slots ? 1 : 0);
	fflush(stdout);
	return true;
}

bool submit_copy_to_slot(uint32_t slot, unsigned w, unsigned h, int* out_sync_fd) {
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
