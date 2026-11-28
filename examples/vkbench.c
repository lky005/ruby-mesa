// P3.6a measurement gate: split submit / waitIdle / readback costs and sweep
// resolution to separate real GPU time from fixed per-submit overhead.
//
// Headless on purpose: no IOSurface, no present. Same object set as vkrotate.
// W/H come from SWFB_W/SWFB_H compile-time defines (-D override).
#include <dlfcn.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <vulkan/vulkan.h>

#include "sweetfb_bridge.h"
#include "rot_spv.h"

#define W SWFB_W
#define H SWFB_H
#define FRAMES 60

static void *icd;
static PFN_vkVoidFunction (*gipa)(VkInstance, const char *);
#define P(inst, name, type) ((type)gipa((inst), (name)))

#define FAIL(step, r)                                                          \
	do {                                                                       \
		printf("FAIL %s -> 0x%x\n", (step), (unsigned)(r));                     \
		return 1;                                                               \
	} while (0)

static uint32_t
find_memory_type(VkPhysicalDevice phys, uint32_t mask, VkMemoryPropertyFlags want,
                 PFN_vkGetPhysicalDeviceMemoryProperties gmp)
{
	VkPhysicalDeviceMemoryProperties mp;
	gmp(phys, &mp);
	for (uint32_t i = 0; i < mp.memoryTypeCount; i++) {
		if ((mask & (1u << i)) &&
		    (mp.memoryTypes[i].propertyFlags & want) == want)
			return i;
	}
	return UINT32_MAX;
}

static double
now_sec(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

int
main(int argc, char **argv)
{
	setvbuf(stdout, NULL, _IONBF, 0);
	setvbuf(stderr, NULL, _IONBF, 0);

	const char *p = argc > 1 ? argv[1] : "./libvulkan_panfrost.dylib";
	int frames = FRAMES;
	if (argc > 2)
		frames = atoi(argv[2]);

	icd = dlopen(p, RTLD_NOW | RTLD_LOCAL);
	if (!icd) {
		printf("dlopen: %s\n", dlerror());
		return 2;
	}
	gipa = (PFN_vkVoidFunction(*)(VkInstance, const char *))
		dlsym(icd, "vk_icdGetInstanceProcAddr");

	VkApplicationInfo app = {.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
	                         .apiVersion = VK_API_VERSION_1_0};
	VkInstanceCreateInfo ici = {.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
	                            .pApplicationInfo = &app};
	VkInstance inst = NULL;
	VkResult r = P(NULL, "vkCreateInstance", PFN_vkCreateInstance)(&ici, NULL, &inst);
	if (r) FAIL("create instance", r);

	uint32_t n = 0;
	P(inst, "vkEnumeratePhysicalDevices", PFN_vkEnumeratePhysicalDevices)(inst, &n, NULL);
	VkPhysicalDevice phys = NULL;
	uint32_t got = 1;
	P(inst, "vkEnumeratePhysicalDevices", PFN_vkEnumeratePhysicalDevices)(inst, &got, &phys);
	if (!phys) FAIL("enumerate", 1);

	PFN_vkGetPhysicalDeviceMemoryProperties gmp =
		P(inst, "vkGetPhysicalDeviceMemoryProperties",
		  PFN_vkGetPhysicalDeviceMemoryProperties);

	float prio = 1.0f;
	VkDeviceQueueCreateInfo qci = {.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
	                               .queueFamilyIndex = 0,
	                               .queueCount = 1,
	                               .pQueuePriorities = &prio};
	VkDeviceCreateInfo dci = {.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
	                          .queueCreateInfoCount = 1,
	                          .pQueueCreateInfos = &qci};
	VkDevice dev = NULL;
	r = P(inst, "vkCreateDevice", PFN_vkCreateDevice)(phys, &dci, NULL, &dev);
	if (r) FAIL("create device", r);

	VkQueue queue = NULL;
	P(inst, "vkGetDeviceQueue", PFN_vkGetDeviceQueue)(dev, 0, 0, &queue);
	if (!queue) FAIL("get queue", 1);

	/* --- target image --- */
	VkImageCreateInfo icinfo = {
		.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
		.imageType = VK_IMAGE_TYPE_2D,
		.format = VK_FORMAT_R8G8B8A8_UNORM,
		.extent = {W, H, 1},
		.mipLevels = 1,
		.arrayLayers = 1,
		.samples = VK_SAMPLE_COUNT_1_BIT,
		.tiling = VK_IMAGE_TILING_OPTIMAL,
		.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
		.sharingMode = VK_SHARING_MODE_EXCLUSIVE,
		.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
	};
	VkImage img = NULL;
	if (P(inst, "vkCreateImage", PFN_vkCreateImage)(dev, &icinfo, NULL, &img))
		FAIL("create image", 1);
	VkMemoryRequirements ireq;
	P(inst, "vkGetImageMemoryRequirements", PFN_vkGetImageMemoryRequirements)(dev, img, &ireq);
	VkMemoryAllocateInfo iai = {
		.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
		.allocationSize = ireq.size,
		.memoryTypeIndex = find_memory_type(phys, ireq.memoryTypeBits, 0, gmp)};
	VkDeviceMemory imem = NULL;
	if (P(inst, "vkAllocateMemory", PFN_vkAllocateMemory)(dev, &iai, NULL, &imem))
		FAIL("alloc image mem", 1);
	P(inst, "vkBindImageMemory", PFN_vkBindImageMemory)(dev, img, imem, 0);

	VkImageViewCreateInfo ivci = {
		.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
		.image = img,
		.viewType = VK_IMAGE_VIEW_TYPE_2D,
		.format = VK_FORMAT_R8G8B8A8_UNORM,
		.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
	VkImageView view = NULL;
	if (P(inst, "vkCreateImageView", PFN_vkCreateImageView)(dev, &ivci, NULL, &view))
		FAIL("create image view", 1);

	/* --- readback buffer --- */
	const uint64_t bytes = (uint64_t)W * H * 4;
	VkBufferCreateInfo bci = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
	                          .size = bytes,
	                          .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT,
	                          .sharingMode = VK_SHARING_MODE_EXCLUSIVE};
	VkBuffer buf = NULL;
	if (P(inst, "vkCreateBuffer", PFN_vkCreateBuffer)(dev, &bci, NULL, &buf))
		FAIL("create buffer", 1);
	VkMemoryRequirements breq;
	P(inst, "vkGetBufferMemoryRequirements", PFN_vkGetBufferMemoryRequirements)(dev, buf, &breq);
	VkMemoryAllocateInfo bai = {
		.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
		.allocationSize = breq.size,
		.memoryTypeIndex = find_memory_type(phys, breq.memoryTypeBits,
		                                    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT, gmp)};
	if (bai.memoryTypeIndex == UINT32_MAX)
		bai.memoryTypeIndex = find_memory_type(phys, breq.memoryTypeBits, 0, gmp);
	VkDeviceMemory bmem = NULL;
	if (P(inst, "vkAllocateMemory", PFN_vkAllocateMemory)(dev, &bai, NULL, &bmem))
		FAIL("alloc buffer mem", 1);
	P(inst, "vkBindBufferMemory", PFN_vkBindBufferMemory)(dev, buf, bmem, 0);

	void *rmap = NULL;
	if (P(inst, "vkMapMemory", PFN_vkMapMemory)(dev, bmem, 0, bytes, 0, &rmap))
		FAIL("map readback", 1);

	uint8_t *copy = malloc((size_t)bytes);
	if (!copy) FAIL("malloc copy", 1);

	/* --- vertex buffer --- */
	static const float verts[9] = {0.0f,  -0.6f, 0.0f,
	                               0.6f,  0.6f,  0.0f,
	                               -0.6f, 0.6f,  0.0f};
	VkBufferCreateInfo vbci = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
	                           .size = sizeof(verts),
	                           .usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
	                           .sharingMode = VK_SHARING_MODE_EXCLUSIVE};
	VkBuffer vbuf = NULL;
	if (P(inst, "vkCreateBuffer", PFN_vkCreateBuffer)(dev, &vbci, NULL, &vbuf))
		FAIL("create vertex buffer", 1);
	VkMemoryRequirements vreq;
	P(inst, "vkGetBufferMemoryRequirements", PFN_vkGetBufferMemoryRequirements)(dev, vbuf, &vreq);
	VkMemoryAllocateInfo vai = {
		.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
		.allocationSize = vreq.size,
		.memoryTypeIndex = find_memory_type(phys, vreq.memoryTypeBits,
		                                    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT, gmp)};
	if (vai.memoryTypeIndex == UINT32_MAX)
		vai.memoryTypeIndex = find_memory_type(phys, vreq.memoryTypeBits, 0, gmp);
	VkDeviceMemory vmem = NULL;
	if (P(inst, "vkAllocateMemory", PFN_vkAllocateMemory)(dev, &vai, NULL, &vmem))
		FAIL("alloc vertex mem", 1);
	P(inst, "vkBindBufferMemory", PFN_vkBindBufferMemory)(dev, vbuf, vmem, 0);
	void *vmap = NULL;
	if (P(inst, "vkMapMemory", PFN_vkMapMemory)(dev, vmem, 0, sizeof(verts), 0, &vmap))
		FAIL("map vertex mem", 1);
	memcpy(vmap, verts, sizeof(verts));

	/* --- uniform buffer --- */
	const uint32_t ubo_size = 64;
	VkBufferCreateInfo ubci = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
	                           .size = ubo_size,
	                           .usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
	                           .sharingMode = VK_SHARING_MODE_EXCLUSIVE};
	VkBuffer ubuf = NULL;
	if (P(inst, "vkCreateBuffer", PFN_vkCreateBuffer)(dev, &ubci, NULL, &ubuf))
		FAIL("create uniform buffer", 1);
	VkMemoryRequirements ureq;
	P(inst, "vkGetBufferMemoryRequirements", PFN_vkGetBufferMemoryRequirements)(dev, ubuf, &ureq);
	VkMemoryAllocateInfo uai = {
		.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
		.allocationSize = ureq.size,
		.memoryTypeIndex = find_memory_type(phys, ureq.memoryTypeBits,
		                                    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
		                                        VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
		                                    gmp)};
	if (uai.memoryTypeIndex == UINT32_MAX)
		uai.memoryTypeIndex = find_memory_type(phys, ureq.memoryTypeBits, 0, gmp);
	VkDeviceMemory umem = NULL;
	if (P(inst, "vkAllocateMemory", PFN_vkAllocateMemory)(dev, &uai, NULL, &umem))
		FAIL("alloc uniform mem", 1);
	P(inst, "vkBindBufferMemory", PFN_vkBindBufferMemory)(dev, ubuf, umem, 0);
	void *umap = NULL;
	if (P(inst, "vkMapMemory", PFN_vkMapMemory)(dev, umem, 0, ubo_size, 0, &umap))
		FAIL("map uniform mem", 1);

	/* --- descriptor set --- */
	VkDescriptorSetLayoutBinding dslb = {
		.binding = 0,
		.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
		.descriptorCount = 1,
		.stageFlags = VK_SHADER_STAGE_VERTEX_BIT};
	VkDescriptorSetLayoutCreateInfo dslci = {
		.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
		.bindingCount = 1,
		.pBindings = &dslb};
	VkDescriptorSetLayout dsl = NULL;
	r = P(inst, "vkCreateDescriptorSetLayout", PFN_vkCreateDescriptorSetLayout)(dev, &dslci,
	                                                                           NULL, &dsl);
	if (r) FAIL("create descriptor set layout", r);

	VkDescriptorPoolSize dps = {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1};
	VkDescriptorPoolCreateInfo dpci = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
	                                   .maxSets = 1,
	                                   .poolSizeCount = 1,
	                                   .pPoolSizes = &dps};
	VkDescriptorPool dpool = NULL;
	r = P(inst, "vkCreateDescriptorPool", PFN_vkCreateDescriptorPool)(dev, &dpci, NULL, &dpool);
	if (r) FAIL("create descriptor pool", r);

	VkDescriptorSetAllocateInfo dsai = {
		.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
		.descriptorPool = dpool,
		.descriptorSetCount = 1,
		.pSetLayouts = &dsl};
	VkDescriptorSet dset = NULL;
	r = P(inst, "vkAllocateDescriptorSets", PFN_vkAllocateDescriptorSets)(dev, &dsai, &dset);
	if (r) FAIL("allocate descriptor set", r);

	VkDescriptorBufferInfo dbi = {ubuf, 0, ubo_size};
	VkWriteDescriptorSet wds = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
	                            .dstSet = dset,
	                            .dstBinding = 0,
	                            .descriptorCount = 1,
	                            .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
	                            .pBufferInfo = &dbi};
	P(inst, "vkUpdateDescriptorSets", PFN_vkUpdateDescriptorSets)(dev, 1, &wds, 0, NULL);

	/* --- shaders --- */
	VkShaderModuleCreateInfo smci = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
	                                 .codeSize = sizeof(rot_vert_spv),
	                                 .pCode = rot_vert_spv};
	VkShaderModule vs = NULL;
	if (P(inst, "vkCreateShaderModule", PFN_vkCreateShaderModule)(dev, &smci, NULL, &vs))
		FAIL("create vert module", 1);
	smci.codeSize = sizeof(frag_spv);
	smci.pCode = frag_spv;
	VkShaderModule fs = NULL;
	if (P(inst, "vkCreateShaderModule", PFN_vkCreateShaderModule)(dev, &smci, NULL, &fs))
		FAIL("create frag module", 1);

	/* --- render pass / framebuffer / pipeline --- */
	VkAttachmentDescription att = {
		.format = VK_FORMAT_R8G8B8A8_UNORM,
		.samples = VK_SAMPLE_COUNT_1_BIT,
		.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
		.storeOp = VK_ATTACHMENT_STORE_OP_STORE,
		.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
		.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
		.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
		.finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL};
	VkAttachmentReference attref = {0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
	VkSubpassDescription sub = {.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS,
	                            .colorAttachmentCount = 1,
	                            .pColorAttachments = &attref};
	VkRenderPassCreateInfo rpci = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
	                               .attachmentCount = 1,
	                               .pAttachments = &att,
	                               .subpassCount = 1,
	                               .pSubpasses = &sub};
	VkRenderPass rp = NULL;
	if (P(inst, "vkCreateRenderPass", PFN_vkCreateRenderPass)(dev, &rpci, NULL, &rp))
		FAIL("create render pass", 1);

	VkFramebufferCreateInfo fbci = {.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
	                                .renderPass = rp,
	                                .attachmentCount = 1,
	                                .pAttachments = &view,
	                                .width = W,
	                                .height = H,
	                                .layers = 1};
	VkFramebuffer vfb = NULL;
	if (P(inst, "vkCreateFramebuffer", PFN_vkCreateFramebuffer)(dev, &fbci, NULL, &vfb))
		FAIL("create framebuffer", 1);

	VkPipelineLayoutCreateInfo plci = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
	                                   .setLayoutCount = 1,
	                                   .pSetLayouts = &dsl};
	VkPipelineLayout pl = NULL;
	r = P(inst, "vkCreatePipelineLayout", PFN_vkCreatePipelineLayout)(dev, &plci, NULL, &pl);
	if (r) FAIL("create pipeline layout", r);

	VkPipelineShaderStageCreateInfo stages[2] = {
		{.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
		 .stage = VK_SHADER_STAGE_VERTEX_BIT,
		 .module = vs,
		 .pName = "main"},
		{.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
		 .stage = VK_SHADER_STAGE_FRAGMENT_BIT,
		 .module = fs,
		 .pName = "main"}};
	static const VkVertexInputBindingDescription vbind = {0, 12,
	                                                      VK_VERTEX_INPUT_RATE_VERTEX};
	static const VkVertexInputAttributeDescription vattr = {0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0};
	VkPipelineVertexInputStateCreateInfo vin = {
		.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
		.vertexBindingDescriptionCount = 1,
		.pVertexBindingDescriptions = &vbind,
		.vertexAttributeDescriptionCount = 1,
		.pVertexAttributeDescriptions = &vattr};
	VkPipelineInputAssemblyStateCreateInfo ia = {
		.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
		.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
	VkViewport vp = {0, 0, W, H, 0, 1};
	VkRect2D sc = {{0, 0}, {W, H}};
	VkPipelineViewportStateCreateInfo vps = {
		.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
		.viewportCount = 1,
		.pViewports = &vp,
		.scissorCount = 1,
		.pScissors = &sc};
	VkPipelineRasterizationStateCreateInfo rs = {
		.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
		.polygonMode = VK_POLYGON_MODE_FILL,
		.cullMode = VK_CULL_MODE_NONE,
		.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE,
		.lineWidth = 1.0f};
	VkPipelineMultisampleStateCreateInfo ms = {
		.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
		.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT};
	VkPipelineColorBlendAttachmentState cba = {
		.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
		                  VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT};
	VkPipelineColorBlendStateCreateInfo cbs = {
		.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
		.attachmentCount = 1,
		.pAttachments = &cba};
	VkGraphicsPipelineCreateInfo gpci = {
		.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
		.stageCount = 2,
		.pStages = stages,
		.pVertexInputState = &vin,
		.pInputAssemblyState = &ia,
		.pViewportState = &vps,
		.pRasterizationState = &rs,
		.pMultisampleState = &ms,
		.pColorBlendState = &cbs,
		.layout = pl,
		.renderPass = rp,
		.subpass = 0};
	VkPipeline pipe = NULL;
	r = P(inst, "vkCreateGraphicsPipelines", PFN_vkCreateGraphicsPipelines)(dev, NULL, 1,
	                                                                       &gpci, NULL, &pipe);
	if (r) FAIL("create pipeline", r);

	/* --- command pool / buffer --- */
	VkCommandPoolCreateInfo cpci = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
	                                .queueFamilyIndex = 0};
	VkCommandPool pool = NULL;
	if (P(inst, "vkCreateCommandPool", PFN_vkCreateCommandPool)(dev, &cpci, NULL, &pool))
		FAIL("create pool", 1);
	VkCommandBufferAllocateInfo cbai = {
		.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
		.commandPool = pool,
		.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
		.commandBufferCount = 1};
	VkCommandBuffer cb = NULL;
	if (P(inst, "vkAllocateCommandBuffers", PFN_vkAllocateCommandBuffers)(dev, &cbai, &cb))
		FAIL("alloc cmd buf", 1);

	/* --- loop --- */
	double t_start = now_sec();
	double t_record = 0, t_submit = 0, t_wait = 0, t_read = 0;
	int failures = 0;

	for (int frame = 0; frame < frames; frame++) {
		double t0 = now_sec();

		float a = (float)frame * (6.28318530718f / 120.0f);
		float c = cosf(a), s = sinf(a);
		float m[16] = {c,  -s, 0, 0,
		               s,  c,  0, 0,
		               0,  0,  1, 0,
		               0,  0,  0, 1};
		memcpy(umap, m, sizeof(m));

		VkCommandBufferBeginInfo cbbi = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
		P(inst, "vkBeginCommandBuffer", PFN_vkBeginCommandBuffer)(cb, &cbbi);

		VkClearValue clear = {.color = {{0.0f, 0.0f, 1.0f, 1.0f}}};
		VkRenderPassBeginInfo rpbi = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
		                              .renderPass = rp,
		                              .framebuffer = vfb,
		                              .renderArea = {{0, 0}, {W, H}},
		                              .clearValueCount = 1,
		                              .pClearValues = &clear};
		P(inst, "vkCmdBeginRenderPass", PFN_vkCmdBeginRenderPass)(cb, &rpbi,
		                                                          VK_SUBPASS_CONTENTS_INLINE);
		P(inst, "vkCmdBindPipeline", PFN_vkCmdBindPipeline)(cb,
		                                                    VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
		P(inst, "vkCmdBindDescriptorSets", PFN_vkCmdBindDescriptorSets)(
			cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pl, 0, 1, &dset, 0, NULL);
		P(inst, "vkCmdSetViewport", PFN_vkCmdSetViewport)(cb, 0, 1, &vp);
		P(inst, "vkCmdSetScissor", PFN_vkCmdSetScissor)(cb, 0, 1, &sc);
		VkDeviceSize vboff = 0;
		P(inst, "vkCmdBindVertexBuffers", PFN_vkCmdBindVertexBuffers)(cb, 0, 1, &vbuf, &vboff);
		P(inst, "vkCmdDraw", PFN_vkCmdDraw)(cb, 3, 1, 0, 0);
		P(inst, "vkCmdEndRenderPass", PFN_vkCmdEndRenderPass)(cb);

		VkBufferImageCopy region = {.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
		                            .imageExtent = {W, H, 1}};
		P(inst, "vkCmdCopyImageToBuffer", PFN_vkCmdCopyImageToBuffer)(
			cb, img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buf, 1, &region);

		VkResult er = P(inst, "vkEndCommandBuffer", PFN_vkEndCommandBuffer)(cb);
		if (er) {
			printf("frame %d: end cb 0x%x\n", frame, er);
			failures++;
			break;
		}
		double t1 = now_sec();

		VkSubmitInfo si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
		                   .commandBufferCount = 1,
		                   .pCommandBuffers = &cb};
		VkResult sr = P(inst, "vkQueueSubmit", PFN_vkQueueSubmit)(queue, 1, &si, NULL);
		if (sr) {
			printf("frame %d: submit 0x%x\n", frame, sr);
			failures++;
			break;
		}
		double t2 = now_sec();

		VkResult wr = P(inst, "vkQueueWaitIdle", PFN_vkQueueWaitIdle)(queue);
		if (wr) {
			printf("frame %d: wait 0x%x\n", frame, wr);
			failures++;
			break;
		}
		double t3 = now_sec();

		memcpy(copy, rmap, (size_t)bytes);
		double t4 = now_sec();

		t_record += t1 - t0;
		t_submit += t2 - t1;
		t_wait += t3 - t2;
		t_read += t4 - t3;

		/* centre pixel must be the triangle colour, not the blue clear */
		const uint8_t *px = copy + ((size_t)(H / 2) * W + W / 2) * 4;
		if (frame == 0 && !(px[0] == 255 && px[1] == 128 && px[2] == 64))
			printf("note: centre pixel %u,%u,%u (expected 255,128,64)\n",
			       px[0], px[1], px[2]);
	}

	double total = now_sec() - t_start;
	if (failures) {
		printf("RESULT: FAILED\n");
		free(copy);
		return 1;
	}

	printf("\n=== %dx%d  %d frames ===\n", W, H, frames);
	printf("total     %.2f s\n", total);
	printf("avg fps   %.2f\n", frames / total);
	printf("record    %.2f ms/frame\n", t_record * 1000.0 / frames);
	printf("submit    %.2f ms/frame   <- BOSync + doorbell + GPU wait + IRQ\n",
	       t_submit * 1000.0 / frames);
	printf("waitIdle  %.2f ms/frame\n", t_wait * 1000.0 / frames);
	printf("readback  %.2f ms/frame\n", t_read * 1000.0 / frames);
	const uint8_t *site = copy + ((size_t)(H / 2) * W + W / 2) * 4;
	printf("px(c)     %u,%u,%u\n", site[0], site[1], site[2]);
	printf("PASS bench\n");

	free(copy);
	return 0;
}