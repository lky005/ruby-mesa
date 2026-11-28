// P3.6 full-3D gate: rotating textured cube, depth buffer, alpha blending.
//
// Scene (NDC, z 0=near .. 1=far):
//   - checkerboard background quad, z=0.9 (texture sampling path)
//   - depth probe: red quad z=0.2 drawn first, blue quad z=0.5 drawn after,
//     same screen rect; with depth testing the red stays, without it the
//     blue overwrites -> unambiguous pass/fail for the depth buffer
//   - cube (24 verts, per-face colour), indexed draw, rotated per frame
//   - transparent green quad z=0.05 over the bottom third (blend path)
//
// Frame 0 is read back and checked at fixed sample points; the animation then
// runs to verify sustained submit/present behaviour. Any unimplemented v9
// entry point prints "[PANVK-STUB] unimplemented: <name>" on stderr.
#include <IOSurface/IOSurfaceRef.h>
#include <dlfcn.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <vulkan/vulkan.h>

#include "sweetfb_bridge.h"
#include "cube3d_spv.h"

#define W SWFB_W
#define H SWFB_H
#define FRAMES 300
#define TEX 64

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

/* pos(3) + uv(2) + colour(4) */
static void
emit_vert(float *v, float x, float y, float z, float u, float w, const float c[4])
{
	v[0] = x; v[1] = y; v[2] = z;
	v[3] = u; v[4] = w;
	v[5] = c[0]; v[6] = c[1]; v[7] = c[2]; v[8] = c[3];
}

int
main(int argc, char **argv)
{
	setvbuf(stdout, NULL, _IONBF, 0);
	setvbuf(stderr, NULL, _IONBF, 0);

	const char *p = argc > 1 ? argv[1] : "./libvulkan_panfrost.dylib";
	int frames = argc > 2 ? atoi(argv[2]) : FRAMES;

	swfb_t fb;
	if (swfb_open(&fb, W, H, SWFB_STRIDE, SWFB_FMT, SWFB_OFF_X, SWFB_OFF_Y)) {
		printf("FAIL display bridge\n");
		return 1;
	}

	icd = dlopen(p, RTLD_NOW | RTLD_LOCAL);
	if (!icd) {
		printf("dlopen: %s\n", dlerror());
		swfb_close(&fb);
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

	VkCommandPoolCreateInfo cpci = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
	                                .queueFamilyIndex = 0};
	VkCommandPool pool = NULL;
	if (P(inst, "vkCreateCommandPool", PFN_vkCreateCommandPool)(dev, &cpci, NULL, &pool))
		FAIL("create pool", 1);
	VkCommandBufferAllocateInfo cbai = {
		.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
		.commandPool = pool,
		.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
		.commandBufferCount = 2};
	VkCommandBuffer cbs[2] = {NULL, NULL};
	if (P(inst, "vkAllocateCommandBuffers", PFN_vkAllocateCommandBuffers)(dev, &cbai, cbs))
		FAIL("alloc cmd bufs", 1);
	VkCommandBuffer setup_cb = cbs[0];
	VkCommandBuffer cb = cbs[1];

	/* --- colour target --- */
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
		FAIL("create colour image", 1);
	VkMemoryRequirements ireq;
	P(inst, "vkGetImageMemoryRequirements", PFN_vkGetImageMemoryRequirements)(dev, img, &ireq);
	VkMemoryAllocateInfo iai = {
		.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
		.allocationSize = ireq.size,
		.memoryTypeIndex = find_memory_type(phys, ireq.memoryTypeBits, 0, gmp)};
	VkDeviceMemory imem = NULL;
	if (P(inst, "vkAllocateMemory", PFN_vkAllocateMemory)(dev, &iai, NULL, &imem))
		FAIL("alloc colour mem", 1);
	P(inst, "vkBindImageMemory", PFN_vkBindImageMemory)(dev, img, imem, 0);

	VkImageViewCreateInfo ivci = {
		.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
		.image = img,
		.viewType = VK_IMAGE_VIEW_TYPE_2D,
		.format = VK_FORMAT_R8G8B8A8_UNORM,
		.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
	VkImageView view = NULL;
	if (P(inst, "vkCreateImageView", PFN_vkCreateImageView)(dev, &ivci, NULL, &view))
		FAIL("create colour view", 1);

	/* --- depth target --- */
	VkImageCreateInfo dcinfo = icinfo;
	dcinfo.format = VK_FORMAT_D32_SFLOAT;
	dcinfo.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
	VkImage dimg = NULL;
	if (P(inst, "vkCreateImage", PFN_vkCreateImage)(dev, &dcinfo, NULL, &dimg))
		FAIL("create depth image", 1);
	VkMemoryRequirements dreq;
	P(inst, "vkGetImageMemoryRequirements", PFN_vkGetImageMemoryRequirements)(dev, dimg, &dreq);
	VkMemoryAllocateInfo dai = {
		.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
		.allocationSize = dreq.size,
		.memoryTypeIndex = find_memory_type(phys, dreq.memoryTypeBits, 0, gmp)};
	VkDeviceMemory dmem = NULL;
	if (P(inst, "vkAllocateMemory", PFN_vkAllocateMemory)(dev, &dai, NULL, &dmem))
		FAIL("alloc depth mem", 1);
	P(inst, "vkBindImageMemory", PFN_vkBindImageMemory)(dev, dimg, dmem, 0);

	VkImageViewCreateInfo dvci = ivci;
	dvci.image = dimg;
	dvci.format = VK_FORMAT_D32_SFLOAT;
	dvci.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
	VkImageView dview = NULL;
	if (P(inst, "vkCreateImageView", PFN_vkCreateImageView)(dev, &dvci, NULL, &dview))
		FAIL("create depth view", 1);

	/* --- readback --- */
	const uint64_t bytes = (uint64_t)W * H * 4;
	VkBufferCreateInfo bci = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
	                          .size = bytes,
	                          .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT,
	                          .sharingMode = VK_SHARING_MODE_EXCLUSIVE};
	VkBuffer rbuf = NULL;
	if (P(inst, "vkCreateBuffer", PFN_vkCreateBuffer)(dev, &bci, NULL, &rbuf))
		FAIL("create readback", 1);
	VkMemoryRequirements breq;
	P(inst, "vkGetBufferMemoryRequirements", PFN_vkGetBufferMemoryRequirements)(dev, rbuf, &breq);
	VkMemoryAllocateInfo bai = {
		.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
		.allocationSize = breq.size,
		.memoryTypeIndex = find_memory_type(phys, breq.memoryTypeBits,
		                                    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT, gmp)};
	if (bai.memoryTypeIndex == UINT32_MAX)
		bai.memoryTypeIndex = find_memory_type(phys, breq.memoryTypeBits, 0, gmp);
	VkDeviceMemory rmem = NULL;
	if (P(inst, "vkAllocateMemory", PFN_vkAllocateMemory)(dev, &bai, NULL, &rmem))
		FAIL("alloc readback mem", 1);
	P(inst, "vkBindBufferMemory", PFN_vkBindBufferMemory)(dev, rbuf, rmem, 0);
	void *rmap = NULL;
	if (P(inst, "vkMapMemory", PFN_vkMapMemory)(dev, rmem, 0, bytes, 0, &rmap))
		FAIL("map readback", 1);

	/* --- vertex buffer: bg(4) red(4) blue(4) cube(24) blend(4) --- */
	enum { V_TOTAL = 40 };
	static const float white[4] = {1, 1, 1, 1};
	static const float redc[4] = {1, 0, 0, 1};
	static const float bluec[4] = {0, 0, 1, 1};
	static const float green_half[4] = {0, 1, 0, 0.5f};
	static const float face_cols[6][4] = {
		{1, 0, 1, 1}, /* -Z front  magenta */
		{0, 1, 1, 1}, /* +Z back   cyan    */
		{1, 0, 0, 1}, /* -X left   red     */
		{0, 1, 0, 1}, /* +X right  green   */
		{1, 1, 0, 1}, /* +Y top    yellow  */
		{0, 0, 1, 1}, /* -Y bottom blue    */
	};
	float verts[V_TOTAL * 9];
	float *v = verts;
	emit_vert(v, -1, -1, 0.9f, 0, 0, white); v += 9;
	emit_vert(v, 1, -1, 0.9f, 8, 0, white); v += 9;
	emit_vert(v, 1, 1, 0.9f, 8, 8, white); v += 9;
	emit_vert(v, -1, 1, 0.9f, 0, 8, white); v += 9;
	emit_vert(v, -0.95f, -0.12f, 0.2f, 0, 0, redc); v += 9;
	emit_vert(v, -0.60f, -0.12f, 0.2f, 0, 0, redc); v += 9;
	emit_vert(v, -0.60f, 0.12f, 0.2f, 0, 0, redc); v += 9;
	emit_vert(v, -0.95f, 0.12f, 0.2f, 0, 0, redc); v += 9;
	emit_vert(v, -0.95f, -0.12f, 0.5f, 0, 0, bluec); v += 9;
	emit_vert(v, -0.60f, -0.12f, 0.5f, 0, 0, bluec); v += 9;
	emit_vert(v, -0.60f, 0.12f, 0.5f, 0, 0, bluec); v += 9;
	emit_vert(v, -0.95f, 0.12f, 0.5f, 0, 0, bluec); v += 9;

#define CUBE_FACE(x0, y0, z0, x1, y1, z1, x2, y2, z2, x3, y3, z3, col)         \
	do {                                                                       \
		emit_vert(v, x0, y0, z0, 0, 0, face_cols[col]); v += 9;                \
		emit_vert(v, x1, y1, z1, 0, 0, face_cols[col]); v += 9;                \
		emit_vert(v, x2, y2, z2, 0, 0, face_cols[col]); v += 9;                \
		emit_vert(v, x3, y3, z3, 0, 0, face_cols[col]); v += 9;                \
	} while (0)
	CUBE_FACE(-0.28f, -0.28f, -0.28f, 0.28f, -0.28f, -0.28f,
	          0.28f, 0.28f, -0.28f, -0.28f, 0.28f, -0.28f, 0);
	CUBE_FACE(0.28f, -0.28f, 0.28f, -0.28f, -0.28f, 0.28f,
	          -0.28f, 0.28f, 0.28f, 0.28f, 0.28f, 0.28f, 1);
	CUBE_FACE(-0.28f, -0.28f, 0.28f, -0.28f, -0.28f, -0.28f,
	          -0.28f, 0.28f, -0.28f, -0.28f, 0.28f, 0.28f, 2);
	CUBE_FACE(0.28f, -0.28f, -0.28f, 0.28f, -0.28f, 0.28f,
	          0.28f, 0.28f, 0.28f, 0.28f, 0.28f, -0.28f, 3);
	CUBE_FACE(-0.28f, 0.28f, -0.28f, 0.28f, 0.28f, -0.28f,
	          0.28f, 0.28f, 0.28f, -0.28f, 0.28f, 0.28f, 4);
	CUBE_FACE(-0.28f, -0.28f, 0.28f, 0.28f, -0.28f, 0.28f,
	          0.28f, -0.28f, -0.28f, -0.28f, -0.28f, -0.28f, 5);
#undef CUBE_FACE
	emit_vert(v, -1, 0.2f, 0.05f, 0, 0, green_half); v += 9;
	emit_vert(v, 1, 0.2f, 0.05f, 0, 0, green_half); v += 9;
	emit_vert(v, 1, 1, 0.05f, 0, 0, green_half); v += 9;
	emit_vert(v, -1, 1, 0.05f, 0, 0, green_half); v += 9;

	VkBufferCreateInfo vbci = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
	                           .size = sizeof(verts),
	                           .usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
	                           .sharingMode = VK_SHARING_MODE_EXCLUSIVE};
	VkBuffer vbuf = NULL;
	if (P(inst, "vkCreateBuffer", PFN_vkCreateBuffer)(dev, &vbci, NULL, &vbuf))
		FAIL("create vertex buffer", 1);
	VkMemoryRequirements vreq;
	P(inst, "vkGetBufferMemoryRequirements", PFN_vkGetBufferMemoryRequirements)(dev, vbuf, &vreq);
	VkMemoryAllocateInfo vaia = {
		.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
		.allocationSize = vreq.size,
		.memoryTypeIndex = find_memory_type(phys, vreq.memoryTypeBits,
		                                    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT, gmp)};
	if (vaia.memoryTypeIndex == UINT32_MAX)
		vaia.memoryTypeIndex = find_memory_type(phys, vreq.memoryTypeBits, 0, gmp);
	VkDeviceMemory vmem = NULL;
	if (P(inst, "vkAllocateMemory", PFN_vkAllocateMemory)(dev, &vaia, NULL, &vmem))
		FAIL("alloc vertex mem", 1);
	P(inst, "vkBindBufferMemory", PFN_vkBindBufferMemory)(dev, vbuf, vmem, 0);
	void *vmap = NULL;
	if (P(inst, "vkMapMemory", PFN_vkMapMemory)(dev, vmem, 0, sizeof(verts), 0, &vmap))
		FAIL("map vertex mem", 1);
	memcpy(vmap, verts, sizeof(verts));

	/* --- index buffer: bg(6) red(6) blue(6) cube(36) blend(6) = 60 --- */
	uint16_t idx[60];
	static const uint16_t quad_pat[6] = {0, 1, 2, 0, 2, 3};
	static const uint16_t quad_vbase[4] = {0, 4, 8, 36};
	static const uint16_t quad_ibase[4] = {0, 6, 12, 54};
	for (int q = 0; q < 4; q++) {
		for (int k = 0; k < 6; k++)
			idx[quad_ibase[q] + k] = (uint16_t)(quad_vbase[q] + quad_pat[k]);
	}
	for (int f = 0; f < 6; f++) {
		uint16_t b = (uint16_t)(12 + f * 4);
		uint16_t *q = idx + 18 + f * 6;
		q[0] = b; q[1] = b + 1; q[2] = b + 2;
		q[3] = b; q[4] = b + 2; q[5] = b + 3;
	}
	VkBufferCreateInfo ibci = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
	                           .size = sizeof(idx),
	                           .usage = VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
	                           .sharingMode = VK_SHARING_MODE_EXCLUSIVE};
	VkBuffer ibuf = NULL;
	if (P(inst, "vkCreateBuffer", PFN_vkCreateBuffer)(dev, &ibci, NULL, &ibuf))
		FAIL("create index buffer", 1);
	VkMemoryRequirements ivreq;
	P(inst, "vkGetBufferMemoryRequirements", PFN_vkGetBufferMemoryRequirements)(dev, ibuf, &ivreq);
	VkMemoryAllocateInfo ivai = {
		.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
		.allocationSize = ivreq.size,
		.memoryTypeIndex = find_memory_type(phys, ivreq.memoryTypeBits,
		                                    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT, gmp)};
	if (ivai.memoryTypeIndex == UINT32_MAX)
		ivai.memoryTypeIndex = find_memory_type(phys, ivreq.memoryTypeBits, 0, gmp);
	VkDeviceMemory ivmem = NULL;
	if (P(inst, "vkAllocateMemory", PFN_vkAllocateMemory)(dev, &ivai, NULL, &ivmem))
		FAIL("alloc index mem", 1);
	P(inst, "vkBindBufferMemory", PFN_vkBindBufferMemory)(dev, ibuf, ivmem, 0);
	void *imap = NULL;
	if (P(inst, "vkMapMemory", PFN_vkMapMemory)(dev, ivmem, 0, sizeof(idx), 0, &imap))
		FAIL("map index mem", 1);
	memcpy(imap, idx, sizeof(idx));

	/* --- texture image + staging --- */
	VkImageCreateInfo tinfo = {
		.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
		.imageType = VK_IMAGE_TYPE_2D,
		.format = VK_FORMAT_R8G8B8A8_UNORM,
		.extent = {TEX, TEX, 1},
		.mipLevels = 1,
		.arrayLayers = 1,
		.samples = VK_SAMPLE_COUNT_1_BIT,
		.tiling = VK_IMAGE_TILING_OPTIMAL,
		.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
		.sharingMode = VK_SHARING_MODE_EXCLUSIVE,
		.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
	};
	VkImage timg = NULL;
	if (P(inst, "vkCreateImage", PFN_vkCreateImage)(dev, &tinfo, NULL, &timg))
		FAIL("create texture image", 1);
	VkMemoryRequirements treq;
	P(inst, "vkGetImageMemoryRequirements", PFN_vkGetImageMemoryRequirements)(dev, timg, &treq);
	VkMemoryAllocateInfo tai = {
		.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
		.allocationSize = treq.size,
		.memoryTypeIndex = find_memory_type(phys, treq.memoryTypeBits, 0, gmp)};
	VkDeviceMemory tmem = NULL;
	if (P(inst, "vkAllocateMemory", PFN_vkAllocateMemory)(dev, &tai, NULL, &tmem))
		FAIL("alloc texture mem", 1);
	P(inst, "vkBindImageMemory", PFN_vkBindImageMemory)(dev, timg, tmem, 0);

	VkImageViewCreateInfo tvci = ivci;
	tvci.image = timg;
	VkImageView tview = NULL;
	if (P(inst, "vkCreateImageView", PFN_vkCreateImageView)(dev, &tvci, NULL, &tview))
		FAIL("create texture view", 1);

	const uint32_t tex_bytes = TEX * TEX * 4;
	VkBufferCreateInfo sbci = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
	                           .size = tex_bytes,
	                           .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
	                           .sharingMode = VK_SHARING_MODE_EXCLUSIVE};
	VkBuffer sbuf = NULL;
	if (P(inst, "vkCreateBuffer", PFN_vkCreateBuffer)(dev, &sbci, NULL, &sbuf))
		FAIL("create staging", 1);
	VkMemoryRequirements sreq;
	P(inst, "vkGetBufferMemoryRequirements", PFN_vkGetBufferMemoryRequirements)(dev, sbuf, &sreq);
	VkMemoryAllocateInfo sai = {
		.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
		.allocationSize = sreq.size,
		.memoryTypeIndex = find_memory_type(phys, sreq.memoryTypeBits,
		                                    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
		                                        VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
		                                    gmp)};
	if (sai.memoryTypeIndex == UINT32_MAX)
		sai.memoryTypeIndex = find_memory_type(phys, sreq.memoryTypeBits, 0, gmp);
	VkDeviceMemory smem = NULL;
	if (P(inst, "vkAllocateMemory", PFN_vkAllocateMemory)(dev, &sai, NULL, &smem))
		FAIL("alloc staging mem", 1);
	P(inst, "vkBindBufferMemory", PFN_vkBindBufferMemory)(dev, sbuf, smem, 0);
	void *smap = NULL;
	if (P(inst, "vkMapMemory", PFN_vkMapMemory)(dev, smem, 0, tex_bytes, 0, &smap))
		FAIL("map staging", 1);
	uint8_t *tp = smap;
	for (uint32_t y = 0; y < TEX; y++) {
		for (uint32_t x = 0; x < TEX; x++) {
			uint8_t on = ((x / 8 + y / 8) & 1) ? 255 : 0;
			uint8_t *q = tp + (y * TEX + x) * 4;
			q[0] = q[1] = q[2] = on;
			q[3] = 255;
		}
	}

	PFN_vkCreateSampler cs = P(inst, "vkCreateSampler", PFN_vkCreateSampler);
	if (!cs) FAIL("missing vkCreateSampler", 1);
	VkSamplerCreateInfo smci = {
		.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
		.magFilter = VK_FILTER_NEAREST,
		.minFilter = VK_FILTER_NEAREST,
		.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST,
		.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
		.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
		.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
		.maxLod = 0.0f};
	VkSampler samp = NULL;
	r = cs(dev, &smci, NULL, &samp);
	printf("sampler -> 0x%x\n", r);
	if (r) FAIL("create sampler", r);

	/* --- uniform buffers: identity at 0, cube matrix at 256 --- */
	const uint32_t ubo_total = 512;
	VkBufferCreateInfo ubci = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
	                           .size = ubo_total,
	                           .usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
	                           .sharingMode = VK_SHARING_MODE_EXCLUSIVE};
	VkBuffer ubuf = NULL;
	if (P(inst, "vkCreateBuffer", PFN_vkCreateBuffer)(dev, &ubci, NULL, &ubuf))
		FAIL("create ubo", 1);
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
		FAIL("alloc ubo mem", 1);
	P(inst, "vkBindBufferMemory", PFN_vkBindBufferMemory)(dev, ubuf, umem, 0);
	float *umat = NULL;
	if (P(inst, "vkMapMemory", PFN_vkMapMemory)(dev, umem, 0, ubo_total, 0, (void **)&umat))
		FAIL("map ubo", 1);
	float identity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
	memcpy(umat, identity, 64);
	float *cube_m = umat + 64; /* byte offset 256 */

	/* --- descriptor layout: b0 UBO (vertex), b1 combined image sampler --- */
	VkDescriptorSetLayoutBinding dslb[2] = {
		{.binding = 0,
		 .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
		 .descriptorCount = 1,
		 .stageFlags = VK_SHADER_STAGE_VERTEX_BIT},
		{.binding = 1,
		 .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
		 .descriptorCount = 1,
		 .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT}};
	VkDescriptorSetLayoutCreateInfo dslci = {
		.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
		.bindingCount = 2,
		.pBindings = dslb};
	VkDescriptorSetLayout dsl = NULL;
	r = P(inst, "vkCreateDescriptorSetLayout", PFN_vkCreateDescriptorSetLayout)(dev, &dslci,
	                                                                           NULL, &dsl);
	if (r) FAIL("create descriptor layout", r);

	VkDescriptorPoolSize dps[2] = {{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 2},
	                               {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2}};
	VkDescriptorPoolCreateInfo dpci = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
	                                   .maxSets = 2,
	                                   .poolSizeCount = 2,
	                                   .pPoolSizes = dps};
	VkDescriptorPool dpool = NULL;
	r = P(inst, "vkCreateDescriptorPool", PFN_vkCreateDescriptorPool)(dev, &dpci, NULL, &dpool);
	if (r) FAIL("create descriptor pool", r);

	VkDescriptorSetAllocateInfo dsai = {
		.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
		.descriptorPool = dpool,
		.descriptorSetCount = 2,
		.pSetLayouts = (VkDescriptorSetLayout[2]){dsl, dsl}};
	VkDescriptorSet dsets[2] = {NULL, NULL};
	r = P(inst, "vkAllocateDescriptorSets", PFN_vkAllocateDescriptorSets)(dev, &dsai, dsets);
	if (r) FAIL("allocate descriptor sets", r);

	VkDescriptorImageInfo dii = {samp, tview, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
	VkDescriptorBufferInfo dbis[2] = {{ubuf, 0, 64}, {ubuf, 256, 64}};
	for (int i = 0; i < 2; i++) {
		VkWriteDescriptorSet wds[2] = {
			{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
			 .dstSet = dsets[i],
			 .dstBinding = 0,
			 .descriptorCount = 1,
			 .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
			 .pBufferInfo = &dbis[i]},
			{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
			 .dstSet = dsets[i],
			 .dstBinding = 1,
			 .descriptorCount = 1,
			 .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
			 .pImageInfo = &dii}};
		P(inst, "vkUpdateDescriptorSets", PFN_vkUpdateDescriptorSets)(dev, 2, wds, 0, NULL);
	}
	VkDescriptorSet set_id = dsets[0];
	VkDescriptorSet set_cube = dsets[1];

	/* --- pipeline layout --- */
	VkPipelineLayoutCreateInfo plci = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
	                                   .setLayoutCount = 1,
	                                   .pSetLayouts = &dsl};
	VkPipelineLayout pl = NULL;
	r = P(inst, "vkCreatePipelineLayout", PFN_vkCreatePipelineLayout)(dev, &plci, NULL, &pl);
	if (r) FAIL("create pipeline layout", r);

	/* --- shader modules --- */
	PFN_vkCreateShaderModule csm = P(inst, "vkCreateShaderModule", PFN_vkCreateShaderModule);
	if (!csm) FAIL("missing vkCreateShaderModule", 1);
	VkShaderModule vs_tex, fs_tex, vs_solid, fs_solid;
	VkShaderModuleCreateInfo smci2 = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
	                                  .codeSize = sizeof(cube3d_tex_vert_spv),
	                                  .pCode = cube3d_tex_vert_spv};
	if (csm(dev, &smci2, NULL, &vs_tex)) FAIL("tex vert module", 1);
	smci2.codeSize = sizeof(cube3d_tex_frag_spv);
	smci2.pCode = cube3d_tex_frag_spv;
	if (csm(dev, &smci2, NULL, &fs_tex)) FAIL("tex frag module", 1);
	smci2.codeSize = sizeof(cube3d_solid_vert_spv);
	smci2.pCode = cube3d_solid_vert_spv;
	if (csm(dev, &smci2, NULL, &vs_solid)) FAIL("solid vert module", 1);
	smci2.codeSize = sizeof(cube3d_solid_frag_spv);
	smci2.pCode = cube3d_solid_frag_spv;
	if (csm(dev, &smci2, NULL, &fs_solid)) FAIL("solid frag module", 1);

	/* --- render pass: colour + depth --- */
	VkAttachmentDescription atts[2] = {
		{.format = VK_FORMAT_R8G8B8A8_UNORM,
		 .samples = VK_SAMPLE_COUNT_1_BIT,
		 .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
		 .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
		 .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
		 .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
		 .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
		 .finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL},
		{.format = VK_FORMAT_D32_SFLOAT,
		 .samples = VK_SAMPLE_COUNT_1_BIT,
		 .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
		 .storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
		 .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
		 .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
		 .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
		 .finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL}};
	VkAttachmentReference cref = {0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
	VkAttachmentReference dref = {1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
	VkSubpassDescription subp = {.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS,
	                             .colorAttachmentCount = 1,
	                             .pColorAttachments = &cref,
	                             .pDepthStencilAttachment = &dref};
	VkRenderPassCreateInfo rpci = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
	                               .attachmentCount = 2,
	                               .pAttachments = atts,
	                               .subpassCount = 1,
	                               .pSubpasses = &subp};
	VkRenderPass rp = NULL;
	if (P(inst, "vkCreateRenderPass", PFN_vkCreateRenderPass)(dev, &rpci, NULL, &rp))
		FAIL("create render pass", 1);

	VkImageView fbviews[2] = {view, dview};
	VkFramebufferCreateInfo fbci = {.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
	                                .renderPass = rp,
	                                .attachmentCount = 2,
	                                .pAttachments = fbviews,
	                                .width = W,
	                                .height = H,
	                                .layers = 1};
	VkFramebuffer vfb = NULL;
	if (P(inst, "vkCreateFramebuffer", PFN_vkCreateFramebuffer)(dev, &fbci, NULL, &vfb))
		FAIL("create framebuffer", 1);

	/* --- pipelines: tex (bg), solid opaque, solid blended --- */
	VkVertexInputBindingDescription vbind = {0, 9 * sizeof(float),
	                                         VK_VERTEX_INPUT_RATE_VERTEX};
	VkVertexInputAttributeDescription vattrs[3] = {
		{0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0},
		{1, 0, VK_FORMAT_R32G32_SFLOAT, 3 * sizeof(float)},
		{2, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 5 * sizeof(float)}};
	VkPipelineVertexInputStateCreateInfo vin = {
		.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
		.vertexBindingDescriptionCount = 1,
		.pVertexBindingDescriptions = &vbind,
		.vertexAttributeDescriptionCount = 3,
		.pVertexAttributeDescriptions = vattrs};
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
	VkPipelineColorBlendAttachmentState cba_opaque = {
		.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
		                  VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT};
	VkPipelineColorBlendAttachmentState cba_blend = {
		.blendEnable = VK_TRUE,
		.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA,
		.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
		.colorBlendOp = VK_BLEND_OP_ADD,
		.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE,
		.dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO,
		.alphaBlendOp = VK_BLEND_OP_ADD,
		.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
		                  VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT};
	VkPipelineColorBlendStateCreateInfo cbs_opaque = {
		.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
		.attachmentCount = 1,
		.pAttachments = &cba_opaque};
	VkPipelineColorBlendStateCreateInfo cbs_blend = {
		.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
		.attachmentCount = 1,
		.pAttachments = &cba_blend};
	VkPipelineDepthStencilStateCreateInfo ds_opaque = {
		.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
		.depthTestEnable = VK_TRUE,
		.depthWriteEnable = VK_TRUE,
		.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL};
	VkPipelineDepthStencilStateCreateInfo ds_blend = ds_opaque;
	ds_blend.depthWriteEnable = VK_FALSE;

	VkPipelineShaderStageCreateInfo st_tex[2] = {
		{.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
		 .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = vs_tex, .pName = "main"},
		{.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
		 .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = fs_tex, .pName = "main"}};
	VkPipelineShaderStageCreateInfo st_solid[2] = {
		{.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
		 .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = vs_solid, .pName = "main"},
		{.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
		 .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = fs_solid, .pName = "main"}};

	PFN_vkCreateGraphicsPipelines cgp =
		P(inst, "vkCreateGraphicsPipelines", PFN_vkCreateGraphicsPipelines);
	if (!cgp) FAIL("missing vkCreateGraphicsPipelines", 1);

	VkGraphicsPipelineCreateInfo gp = {
		.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
		.stageCount = 2,
		.pStages = st_tex,
		.pVertexInputState = &vin,
		.pInputAssemblyState = &ia,
		.pViewportState = &vps,
		.pRasterizationState = &rs,
		.pMultisampleState = &ms,
		.pColorBlendState = &cbs_opaque,
		.pDepthStencilState = &ds_opaque,
		.layout = pl,
		.renderPass = rp,
		.subpass = 0};
	VkPipeline pipe_tex = NULL;
	VkPipeline pipe_solid = NULL;
	VkPipeline pipe_blend = NULL;
	r = cgp(dev, NULL, 1, &gp, NULL, &pipe_tex);
	printf("pipeline tex -> 0x%x\n", r);
	if (r) FAIL("create tex pipeline", r);
	gp.pStages = st_solid;
	r = cgp(dev, NULL, 1, &gp, NULL, &pipe_solid);
	printf("pipeline solid -> 0x%x\n", r);
	if (r) FAIL("create solid pipeline", r);
	gp.pColorBlendState = &cbs_blend;
	gp.pDepthStencilState = &ds_blend;
	r = cgp(dev, NULL, 1, &gp, NULL, &pipe_blend);
	printf("pipeline blend -> 0x%x\n", r);
	if (r) FAIL("create blend pipeline", r);

	/* --- setup pass: upload the checkerboard --- */
	PFN_vkCmdPipelineBarrier cpb = P(inst, "vkCmdPipelineBarrier", PFN_vkCmdPipelineBarrier);
	PFN_vkCmdCopyBufferToImage cbi =
		P(inst, "vkCmdCopyBufferToImage", PFN_vkCmdCopyBufferToImage);
	if (!cpb || !cbi) FAIL("missing barrier/copy entry", 1);

	VkCommandBufferBeginInfo cbbi = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
	P(inst, "vkBeginCommandBuffer", PFN_vkBeginCommandBuffer)(setup_cb, &cbbi);
	VkImageMemoryBarrier b1 = {
		.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
		.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
		.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
		.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
		.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
		.image = timg,
		.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1},
		.srcAccessMask = 0,
		.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT};
	cpb(setup_cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
	    0, 0, NULL, 0, NULL, 1, &b1);
	VkBufferImageCopy region = {.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
	                            .imageExtent = {TEX, TEX, 1}};
	cbi(setup_cb, sbuf, timg, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
	VkImageMemoryBarrier b2 = b1;
	b2.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
	b2.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
	b2.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
	b2.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
	cpb(setup_cb, VK_PIPELINE_STAGE_TRANSFER_BIT,
	    VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, NULL, 0, NULL, 1, &b2);
	if (P(inst, "vkEndCommandBuffer", PFN_vkEndCommandBuffer)(setup_cb))
		FAIL("end setup cb", 1);
	VkSubmitInfo si0 = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
	                    .commandBufferCount = 1,
	                    .pCommandBuffers = &setup_cb};
	if (P(inst, "vkQueueSubmit", PFN_vkQueueSubmit)(queue, 1, &si0, NULL))
		FAIL("submit setup", 1);
	if (P(inst, "vkQueueWaitIdle", PFN_vkQueueWaitIdle)(queue))
		FAIL("wait setup", 1);

	/* --- frame loop --- */
	PFN_vkCmdBeginRenderPass cbrp = P(inst, "vkCmdBeginRenderPass", PFN_vkCmdBeginRenderPass);
	PFN_vkCmdEndRenderPass cerp = P(inst, "vkCmdEndRenderPass", PFN_vkCmdEndRenderPass);
	PFN_vkCmdBindPipeline cbp = P(inst, "vkCmdBindPipeline", PFN_vkCmdBindPipeline);
	PFN_vkCmdBindDescriptorSets cbds =
		P(inst, "vkCmdBindDescriptorSets", PFN_vkCmdBindDescriptorSets);
	PFN_vkCmdSetViewport cvs = P(inst, "vkCmdSetViewport", PFN_vkCmdSetViewport);
	PFN_vkCmdSetScissor css = P(inst, "vkCmdSetScissor", PFN_vkCmdSetScissor);
	PFN_vkCmdBindVertexBuffers cbvb =
		P(inst, "vkCmdBindVertexBuffers", PFN_vkCmdBindVertexBuffers);
	PFN_vkCmdBindIndexBuffer cbib =
		P(inst, "vkCmdBindIndexBuffer", PFN_vkCmdBindIndexBuffer);
	PFN_vkCmdDraw cdr = P(inst, "vkCmdDraw", PFN_vkCmdDraw);
	PFN_vkCmdDrawIndexed cdri = P(inst, "vkCmdDrawIndexed", PFN_vkCmdDrawIndexed);
	PFN_vkCmdCopyImageToBuffer ccib =
		P(inst, "vkCmdCopyImageToBuffer", PFN_vkCmdCopyImageToBuffer);
	PFN_vkEndCommandBuffer cecb = P(inst, "vkEndCommandBuffer", PFN_vkEndCommandBuffer);
	PFN_vkQueueSubmit cqs = P(inst, "vkQueueSubmit", PFN_vkQueueSubmit);
	PFN_vkQueueWaitIdle cqw = P(inst, "vkQueueWaitIdle", PFN_vkQueueWaitIdle);
	if (!cbrp || !cerp || !cbp || !cbds || !cvs || !css || !cbvb || !cbib ||
	    !cdr || !cdri || !ccib || !cecb || !cqs || !cqw)
		FAIL("missing frame entry points", 1);

	VkClearValue clears[2];
	clears[0].color.float32[0] = 0.0f;
	clears[0].color.float32[1] = 0.0f;
	clears[0].color.float32[2] = 0.0f;
	clears[0].color.float32[3] = 1.0f;
	clears[1].depthStencil.depth = 1.0f;
	clears[1].depthStencil.stencil = 0;

	VkDeviceSize vboff = 0;
	double t_start = now_sec();
	double t_render = 0, t_repack = 0, t_present = 0;
	uint32_t last_swap = 0;
	int failures = 0, checked = 0;
	uint8_t *copy = malloc((size_t)bytes);
	if (!copy) FAIL("malloc copy", 1);

	for (int frame = 0; frame < frames; frame++) {
		double t0 = now_sec();

		float ay = (float)frame * (6.28318530718f / 240.0f);
		float ax = 0.35f + 0.15f * sinf((float)frame * 0.05f);
		float cy = cosf(ay), sy = sinf(ay), cx = cosf(ax), sx = sinf(ax);
		cube_m[0] = cy;          cube_m[1] = 0;  cube_m[2] = -sy; cube_m[3] = 0;
		cube_m[4] = sy * sx;     cube_m[5] = cx; cube_m[6] = cy * sx; cube_m[7] = 0;
		cube_m[8] = sy * cx;     cube_m[9] = -sx; cube_m[10] = cy * cx; cube_m[11] = 0;
		cube_m[12] = 0;          cube_m[13] = 0; cube_m[14] = 0.52f; cube_m[15] = 1;

		P(inst, "vkBeginCommandBuffer", PFN_vkBeginCommandBuffer)(cb, &cbbi);
		VkRenderPassBeginInfo rpbi = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
		                              .renderPass = rp,
		                              .framebuffer = vfb,
		                              .renderArea = {{0, 0}, {W, H}},
		                              .clearValueCount = 2,
		                              .pClearValues = clears};
		cbrp(cb, &rpbi, VK_SUBPASS_CONTENTS_INLINE);
		cvs(cb, 0, 1, &vp);
		css(cb, 0, 1, &sc);
		cbvb(cb, 0, 1, &vbuf, &vboff);

		/* 1. textured background */
		cbp(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe_tex);
		cbds(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pl, 0, 1, &set_id, 0, NULL);
		cbib(cb, ibuf, 0, VK_INDEX_TYPE_UINT16);
		cdri(cb, 6, 1, 0, 0, 0);

		/* 2. depth probe: red (near) first, blue (far) second, same rect */
		cbp(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe_solid);
		cbds(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pl, 0, 1, &set_id, 0, NULL);
		cdri(cb, 6, 1, 6, 0, 0);
		cdri(cb, 6, 1, 12, 0, 0);

		/* 3. cube, indexed, rotated */
		cbds(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pl, 0, 1, &set_cube, 0, NULL);
		cdri(cb, 36, 1, 18, 0, 0);

		/* 4. translucent panel */
		cbp(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe_blend);
		cbds(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pl, 0, 1, &set_id, 0, NULL);
		cdri(cb, 6, 1, 54, 0, 0);

		cerp(cb);
		VkBufferImageCopy rr = {.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
		                        .imageExtent = {W, H, 1}};
		ccib(cb, img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, rbuf, 1, &rr);
		if (cecb(cb)) {
			printf("frame %d: end cb failed\n", frame);
			failures++;
			break;
		}
		VkSubmitInfo si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
		                   .commandBufferCount = 1,
		                   .pCommandBuffers = &cb};
		if (cqs(queue, 1, &si, NULL)) {
			printf("frame %d: submit failed\n", frame);
			failures++;
			break;
		}
		if (cqw(queue)) {
			printf("frame %d: wait failed\n", frame);
			failures++;
			break;
		}
		double t1 = now_sec();

		memcpy(copy, rmap, (size_t)bytes);
		/* repack RGBA -> BGRA straight into the surface; alpha forced
		 * opaque so the compositor never treats the panel as translucent */
		{
			const uint8_t *src = copy;
			for (uint32_t y = 0; y < H; y++) {
				const uint8_t *srow = src + (size_t)y * W * 4;
				uint8_t *drow = fb.base + (size_t)y * fb.bpr;
				for (uint32_t x = 0; x < W; x++) {
					const uint8_t *sp = srow + x * 4;
					uint8_t *dp = drow + x * 4;
					dp[0] = sp[2];
					dp[1] = sp[1];
					dp[2] = sp[0];
					dp[3] = 255;
				}
			}
		}
		if (!checked && frame == 0) {
			checked = 1;
			const uint8_t *px_red =
				copy + ((size_t)(H / 2) * W + (uint32_t)(W * 0.1125)) * 4;
			const uint8_t *px_bg =
				copy + ((size_t)(H * 5 / 100) * W + (uint32_t)(W * 0.95)) * 4;
			const uint8_t *px_top =
				copy + ((size_t)(H * 6 / 100) * W + W / 2) * 4;
			const uint8_t *px_blend =
				copy + ((size_t)(H * 85 / 100) * W + W / 2) * 4;
			const uint8_t *px_cube =
				copy + ((size_t)(H / 2) * W + W / 2) * 4;
			int is_checker = (px_bg[0] == 0 || px_bg[0] == 255) &&
			                 px_bg[0] == px_bg[1] && px_bg[1] == px_bg[2];
			int is_checker_top = (px_top[0] == 0 || px_top[0] == 255) &&
			                     px_top[0] == px_top[1] && px_top[1] == px_top[2];
			uint32_t n_black = 0, n_white = 0;
			for (uint32_t yy = 0; yy < H; yy += 16) {
				for (uint32_t xx = 0; xx < W; xx += 16) {
					const uint8_t *q = copy + ((size_t)yy * W + xx) * 4;
					if (q[0] == 0 && q[1] == 0 && q[2] == 0)
						n_black++;
					else if (q[0] == 255 && q[1] == 255 && q[2] == 255)
						n_white++;
				}
			}
			int ok_depth = px_red[0] > 200 && px_red[1] < 60 && px_red[2] < 60;
			int ok_tex = is_checker && is_checker_top && n_black > 100 && n_white > 100;
			int ok_blend = px_blend[1] > 100 && px_blend[1] < 220 &&
			               px_blend[1] > px_blend[0] + 40;
			int ok_cube = px_cube[0] > 200 && px_cube[1] < 60 && px_cube[2] > 200;
			printf("f0px red=%u,%u,%u bg=%u,%u,%u top=%u,%u,%u "
			       "blend=%u,%u,%u cube=%u,%u,%u\n",
			       px_red[0], px_red[1], px_red[2], px_bg[0], px_bg[1], px_bg[2],
			       px_top[0], px_top[1], px_top[2], px_blend[0], px_blend[1],
			       px_blend[2], px_cube[0], px_cube[1], px_cube[2]);
			printf("CHK depth=%s tex=%s blend=%s cube=%s black=%u white=%u\n",
			       ok_depth ? "OK" : "BAD", ok_tex ? "OK" : "BAD",
			       ok_blend ? "OK" : "BAD", ok_cube ? "OK" : "BAD",
			       n_black, n_white);
			uint32_t g_min = H, g_max = 0, g_n = 0;
			for (uint32_t yy = 0; yy < H; yy += 4) {
				for (uint32_t xx = 0; xx < W; xx += 4) {
					const uint8_t *q = copy + ((size_t)yy * W + xx) * 4;
					if (q[1] > 100 && q[1] > q[0] + 40 && q[1] > q[2] + 40) {
						g_n++;
						if (yy < g_min) g_min = yy;
						if (yy > g_max) g_max = yy;
					}
				}
			}
			printf("green px n=%u rows %u..%u\n", g_n, g_min, g_max);
			if (!ok_depth || !ok_blend || !ok_cube)
				failures++;
		}
		double t2 = now_sec();

		if (swfb_present(&fb, &last_swap)) {
			printf("frame %d: present failed\n", frame);
			failures++;
			break;
		}
		double t3 = now_sec();
		t_render += t1 - t0;
		t_repack += t2 - t1;
		t_present += t3 - t2;

		if ((frame + 1) % 100 == 0) {
			double el = now_sec() - t_start;
			printf("frame %d/%d  %.1f fps\n", frame + 1, frames, (frame + 1) / el);
		}
	}

	double total = now_sec() - t_start;
	if (failures) {
		printf("RESULT: FAILED\n");
		free(copy);
		swfb_close(&fb);
		return 1;
	}
	printf("\n=== %dx%d  %d frames ===\n", W, H, frames);
	printf("total     %.2f s\n", total);
	printf("avg fps   %.2f\n", frames / total);
	printf("render    %.2f ms/frame\n", t_render * 1000.0 / frames);
	printf("repack    %.2f ms/frame\n", t_repack * 1000.0 / frames);
	printf("present   %.2f ms/frame\n", t_present * 1000.0 / frames);
	printf("last swap %u\n", last_swap);
	printf("PASS cube3d %d frames\n", frames);

	free(copy);
	swfb_close(&fb);
	return 0;
}