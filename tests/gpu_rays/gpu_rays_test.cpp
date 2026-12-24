// Sight rays between people standing on a real level's AI map, three ways: the engine's full ray query, its
// ray_query_sight (console variable sight_rays) and the compute shader sight_rays.cs. Answers and times.
//   gpu_rays_test LEVEL.cform LEVEL.ai gamemtl.xr shader.spv [part of the graphics card's name]
#include "stdafx.h"
#include "xrCDB.h"
#include "sse_intersect.h"
#include <algorithm>
#include <chrono>
#include <fstream>
#include <map>
#include <random>
#include <vulkan/vulkan.h>

typedef std::vector<char> bytes;
static bytes read_file(const char* name)
{
	std::ifstream f(name, std::ios::binary);
	bytes b((std::istreambuf_iterator<char>(f)), {});
	if (b.empty()) { printf("cannot read %s\n", name); exit(2); }
	return b;
}
static double now_us() { return std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

// gamemtl.xr: transparency by material number in the level file
struct material { float vis; };
static const char* chunk(const char* p, const char* end, u32 id, u32& size)
{
	while (p + 8 <= end)
	{
		u32 h[2]; memcpy(h, p, 8);
		if (h[0] == id) { size = h[1]; return p + 8; }
		p += 8 + h[1];
	}
	return 0;
}
static std::map<u32, float> read_materials(const bytes& b)
{
	std::map<u32, float> r; u32 size;
	const char* list = chunk(b.data(), b.data() + b.size(), 0x1002, size);
	for (const char *p = list, *end = list + size; p < end;)
	{
		u32 h[2]; memcpy(h, p, 8); p += 8;
		u32 s, id; const char* m = chunk(p, p + h[1], 0x1000, s); memcpy(&id, m, 4);
		const char* f = chunk(p, p + h[1], 0x1003, s); float v; memcpy(&v, f + 8, 4);
		r[id] = v; p += h[1];
	}
	return r;
}

struct ray { Fvector start; float range; Fvector dir; float threshold; };
struct node { Fvector lo; u32 first; Fvector hi; u32 second; };

static CDB::MODEL model;
static std::vector<float> transparency(1 << 14, 0.f);

static bool opaque(const CDB::TRI& t) { return transparency[t.material] == 0; }

typedef std::vector<std::pair<float, u32>> hit_list; // distance, triangle

// CObjectSpace::RayQuery (_RayQuery2) or RayQuerySight for the static mesh, with the callback of Vision::o_trace
static float cpu_ray(CDB::COLLIDER& c, const ray& r, hit_list& hits, bool sight)
{
	c.ray_options(CDB::OPT_CULL);
	if (sight) c.ray_query_sight(&model, r.start, r.dir, r.range, opaque);
	else c.ray_query(&model, r.start, r.dir, r.range);
	hits.clear();
	for (int i = 0; i < c.r_count(); ++i) hits.push_back({c.r_begin()[i].range, u32(c.r_begin()[i].id)});
	std::sort(hits.begin(), hits.end());
	float left = 1;
	for (auto& h : hits) { left *= transparency[model.get_tris()[h.second].material]; if (!(left > r.threshold)) break; }
	return left;
}

// Up to the distance of the first opaque triangle both lists must be the same, triangle by triangle
static bool same_hits(const hit_list& full, const hit_list& sight)
{
	float end = 1e30f;
	for (auto& h : full) if (transparency[model.get_tris()[h.second].material] == 0) { end = h.first; break; }
	for (size_t i = 0; i < full.size() && full[i].first <= end; ++i) if (i >= sight.size() || sight[i] != full[i]) return false;
	return !full.empty() || sight.empty();
}

static u32 depth_of(const std::vector<node>& n)
{
	std::vector<std::pair<u32, u32>> todo{{0, 1}}; u32 deepest = 0;
	while (!todo.empty())
	{
		auto [i, d] = todo.back(); todo.pop_back(); deepest = std::max(deepest, d);
		for (u32 k : {n[i].first, n[i].second}) if (!(k >> 31)) todo.push_back({k, d + 1});
	}
	return deepest;
}

#define VK(x) do { VkResult r_ = (x); if (r_) { printf("vulkan: %d at line %d\n", r_, __LINE__); exit(3); } } while (0)
struct gpu
{
	VkInstance instance; VkPhysicalDevice phys; VkDevice dev; VkQueue queue; u32 family = 0; float tick;
	VkPhysicalDeviceMemoryProperties mem; std::string name;
	VkCommandPool pool; VkQueryPool stamps; VkPipeline pipe; VkPipelineLayout layout; VkDescriptorSetLayout set_layout; VkDescriptorSet set;
	struct buffer { VkBuffer b; VkDeviceMemory m; void* p = 0; VkDeviceSize size; };

	buffer make(VkDeviceSize size, VkBufferUsageFlags use, bool host, bool cached = false)
	{
		buffer r; r.size = size;
		VkBufferCreateInfo i{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO}; i.size = size; i.usage = use | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
		VK(vkCreateBuffer(dev, &i, 0, &r.b));
		VkMemoryRequirements q; vkGetBufferMemoryRequirements(dev, r.b, &q);
		VkMemoryPropertyFlags want = host ? VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT | (cached ? VK_MEMORY_PROPERTY_HOST_CACHED_BIT : 0) : VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
		VkMemoryAllocateInfo a{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO}; a.allocationSize = q.size;
		for (a.memoryTypeIndex = 0; a.memoryTypeIndex < mem.memoryTypeCount; ++a.memoryTypeIndex)
			if ((q.memoryTypeBits >> a.memoryTypeIndex & 1) && (mem.memoryTypes[a.memoryTypeIndex].propertyFlags & want) == want) break;
		VK(vkAllocateMemory(dev, &a, 0, &r.m)); VK(vkBindBufferMemory(dev, r.b, r.m, 0));
		if (host) VK(vkMapMemory(dev, r.m, 0, size, 0, &r.p));
		return r;
	}
	template <class F> void run(F record)
	{
		VkCommandBuffer c; VkCommandBufferAllocateInfo a{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO}; a.commandPool = pool; a.commandBufferCount = 1;
		VK(vkAllocateCommandBuffers(dev, &a, &c));
		VkCommandBufferBeginInfo b{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO}; VK(vkBeginCommandBuffer(c, &b));
		record(c);
		VK(vkEndCommandBuffer(c));
		VkSubmitInfo s{VK_STRUCTURE_TYPE_SUBMIT_INFO}; s.commandBufferCount = 1; s.pCommandBuffers = &c;
		VK(vkQueueSubmit(queue, 1, &s, 0)); VK(vkQueueWaitIdle(queue)); vkFreeCommandBuffers(dev, pool, 1, &c);
	}
	buffer upload(const void* data, size_t size)
	{
		buffer h = make(size, 0, true), d = make(size, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, false);
		memcpy(h.p, data, size);
		run([&](VkCommandBuffer c) { VkBufferCopy r{0, 0, size}; vkCmdCopyBuffer(c, h.b, d.b, 1, &r); });
		vkDestroyBuffer(dev, h.b, 0); vkFreeMemory(dev, h.m, 0);
		return d;
	}
	bool open(const char* want, const bytes& spv)
	{
		VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO}; app.apiVersion = VK_API_VERSION_1_1;
		VkInstanceCreateInfo ii{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO}; ii.pApplicationInfo = &app;
		if (vkCreateInstance(&ii, 0, &instance)) return false;
		u32 n = 0; vkEnumeratePhysicalDevices(instance, &n, 0); std::vector<VkPhysicalDevice> all(n); vkEnumeratePhysicalDevices(instance, &n, all.data());
		phys = 0;
		for (auto p : all) { VkPhysicalDeviceProperties q; vkGetPhysicalDeviceProperties(p, &q); if (!phys && strstr(q.deviceName, want)) { phys = p; name = q.deviceName; tick = q.limits.timestampPeriod; } }
		if (!phys) return false;
		vkGetPhysicalDeviceMemoryProperties(phys, &mem);
		float one = 1; VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO}; qi.queueCount = 1; qi.pQueuePriorities = &one;
		VkDeviceCreateInfo di{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO}; di.queueCreateInfoCount = 1; di.pQueueCreateInfos = &qi;
		VK(vkCreateDevice(phys, &di, 0, &dev)); vkGetDeviceQueue(dev, 0, 0, &queue);
		VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO}; VK(vkCreateCommandPool(dev, &pi, 0, &pool));
		VkQueryPoolCreateInfo ti{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO}; ti.queryType = VK_QUERY_TYPE_TIMESTAMP; ti.queryCount = 2; VK(vkCreateQueryPool(dev, &ti, 0, &stamps));

		VkDescriptorSetLayoutBinding b[7]; for (u32 i = 0; i < 7; ++i) b[i] = {i, i == 6 ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, 0};
		VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO}; li.bindingCount = 7; li.pBindings = b; VK(vkCreateDescriptorSetLayout(dev, &li, 0, &set_layout));
		VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO}; pl.setLayoutCount = 1; pl.pSetLayouts = &set_layout; VK(vkCreatePipelineLayout(dev, &pl, 0, &layout));
		VkShaderModuleCreateInfo si{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO}; si.codeSize = spv.size(); si.pCode = (const u32*)spv.data();
		VkShaderModule sm; VK(vkCreateShaderModule(dev, &si, 0, &sm));
		VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO}; ci.layout = layout;
		ci.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, 0, 0, VK_SHADER_STAGE_COMPUTE_BIT, sm, "main", 0};
		VK(vkCreateComputePipelines(dev, 0, 1, &ci, 0, &pipe));
		VkDescriptorPoolSize ps[2] = {{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 6}, {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1}};
		VkDescriptorPoolCreateInfo dp{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO}; dp.maxSets = 1; dp.poolSizeCount = 2; dp.pPoolSizes = ps;
		VkDescriptorPool pool2; VK(vkCreateDescriptorPool(dev, &dp, 0, &pool2));
		VkDescriptorSetAllocateInfo sa{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO}; sa.descriptorPool = pool2; sa.descriptorSetCount = 1; sa.pSetLayouts = &set_layout; VK(vkAllocateDescriptorSets(dev, &sa, &set));
		return true;
	}
	void bind(const buffer (&b)[7])
	{
		for (u32 i = 0; i < 7; ++i)
		{
			VkDescriptorBufferInfo d{b[i].b, 0, VK_WHOLE_SIZE}; VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
			w.dstSet = set; w.dstBinding = i; w.descriptorCount = 1; w.descriptorType = i == 6 ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER; w.pBufferInfo = &d;
			vkUpdateDescriptorSets(dev, 1, &w, 0, 0);
		}
	}
};

int main(int argc, char** argv)
{
	if (argc < 5) { puts("see the first lines of this file"); return 2; }
	bytes cform = read_file(argv[1]), ai = read_file(argv[2]), spv = read_file(argv[4]);
	std::map<u32, float> mtl = read_materials(read_file(argv[3]));
	for (auto& m : mtl) if (m.first < transparency.size()) transparency[m.first] = m.second;

	u32 h[3]; memcpy(h, cform.data(), 12);
	Fvector* verts = (Fvector*)(cform.data() + 36); CDB::TRI* tris = (CDB::TRI*)(verts + h[1]);
	double t0 = now_us();
	model.build(verts, h[1], tris, h[2]);
	printf("%u triangles, tree built in %.0f ms\n", h[2], (now_us() - t0) / 1000);
	u32 unknown = 0, clear = 0;
	for (u32 i = 0; i < h[2]; ++i) { auto m = mtl.find(tris[i].material); unknown += m == mtl.end(); clear += m != mtl.end() && m->second > 0; }
	printf("see-through triangles %.1f %%, without a material %u\n", 100. * clear / h[2], unknown);

	// Flat copy of the tree
	Opcode::AABBNoLeafNode* first = 0; u32 count = 0;
	{
		struct open_model { Opcode::OPCODE_Model* tree; };
		Opcode::OPCODE_Model* tree = ((open_model*)&model)->tree;
		first = (Opcode::AABBNoLeafNode*)((const Opcode::AABBNoLeafTree*)tree->GetTree())->GetNodes(); count = tree->GetNbNodes();
	}
	t0 = now_us();
	std::vector<node> nodes(count);
	auto link = [&](uintptr_t d) { return d & 1 ? u32(d >> 1) | 0x80000000u : u32((Opcode::AABBNoLeafNode*)d - first); };
	for (u32 i = 0; i < count; ++i)
	{
		const Fvector &c = (Fvector&)first[i].mAABB.mCenter, &e = (Fvector&)first[i].mAABB.mExtents;
		nodes[i].lo.sub(c, e); nodes[i].hi.add(c, e); nodes[i].first = link(first[i].mData); nodes[i].second = link(first[i].mData2);
	}
	std::vector<u32> flat(size_t(h[2]) * 4);
	for (u32 i = 0; i < h[2]; ++i) { memcpy(&flat[i * 4], tris[i].verts, 12); flat[i * 4 + 3] = tris[i].material; }
	double t_flat = now_us() - t0;
	printf("tree depth %u, copy for the card %.1f MB made in %.1f ms\n", depth_of(nodes), (count * 32. + h[2] * 16. + h[1] * 12.) / 1048576, t_flat / 1000);

	// People on the AI map
	u32 vc; memcpy(&vc, ai.data() + 4, 4); float cell, size_y; memcpy(&cell, ai.data() + 8, 4); memcpy(&size_y, ai.data() + 12, 4);
	Fbox bb; memcpy(&bb, ai.data() + 16, 24);
	const u32 row = u32((bb.max.z - bb.min.z) / cell + 1.5f);
	auto place = [&](u32 v)
	{
		const u8* p = (const u8*)ai.data() + 56 + v * 23 + 18; const u32 xz = p[0] | p[1] << 8 | p[2] << 16; const u32 y = p[3] | p[4] << 8;
		return Fvector().set(xz / row * cell + bb.min.x, y / 65535.f * size_y + bb.min.y, xz % row * cell + bb.min.z);
	};
	std::mt19937 rng(7);

	gpu g; const bool card = g.open(argc > 5 ? argv[5] : "NVIDIA", spv);
	gpu::buffer b[7], up, back;
	const u32 most = 65536;
	if (card)
	{
		b[0] = g.upload(nodes.data(), nodes.size() * 32); b[1] = g.upload(flat.data(), flat.size() * 4); b[2] = g.upload(verts, h[1] * 12ull); b[3] = g.upload(transparency.data(), transparency.size() * 4);
		b[4] = g.make(most * 32, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, false); b[5] = g.make(most * 8, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, false); b[6] = g.make(16, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, true);
		up = g.make(most * 32, 0, true); back = g.make(most * 8, 0, true, true);
		g.bind(b); printf("card: %s\n", g.name.c_str());
	}
	else puts("no such graphics card: processor only");


	printf("%6s %7s | %9s %7s | %11s %7s | %8s %7s | %8s %7s\n", "people", "rays", "engine us", "us/ray", "sight us", "us/ray", "card us", "us/ray", "blocked", "differ");
	u32 all_rays = 0, all_differ = 0, all_sight = 0; double sum_engine = 0, sum_sight = 0;
	for (u32 people : {12u, 52u, 100u, 200u})
	for (u32 place_nr = 0; place_nr < 3; ++place_nr)
	{
		const float radius = people <= 52 ? 45.f : 90.f;
		std::vector<Fvector> feet;
		while (feet.size() < people)
		{
			feet.clear(); const Fvector c = place(rng() % vc);
			for (u32 tries = 0; tries < 2000000 && feet.size() < people; ++tries) { Fvector p = place(rng() % vc); if (p.distance_to_sqr(c) < radius * radius) feet.push_back(p); }
		}
		std::vector<ray> rays;
		for (auto& a : feet) for (auto& o : feet) if (&a != &o)
		{
			ray r; r.start = a; r.start.y += 1.6f; Fvector to = o; to.y += .2f + (rng() % 1000) * .0015f;
			r.dir.sub(to, r.start); r.range = r.dir.magnitude(); if (r.range < .1f) continue; r.dir.mul(1 / r.range); r.threshold = .25f; rays.push_back(r);
		}
		if (rays.size() > most) rays.resize(most);
		CDB::COLLIDER c; std::vector<float> cpu(rays.size()), cpu2(rays.size()); hit_list hits, hits2; double best = 1e30, best2 = 1e30;
		for (u32 rep = 0; rep < 3; ++rep)
		{
			t0 = now_us(); for (size_t i = 0; i < rays.size(); ++i) cpu[i] = cpu_ray(c, rays[i], hits, false); best = std::min(best, now_us() - t0);
			t0 = now_us(); for (size_t i = 0; i < rays.size(); ++i) cpu2[i] = cpu_ray(c, rays[i], hits2, true); best2 = std::min(best2, now_us() - t0);
		}
		for (size_t i = 0; i < rays.size(); ++i)
		{
			cpu_ray(c, rays[i], hits, false); cpu_ray(c, rays[i], hits2, true);
			all_sight += cpu[i] != cpu2[i] || !same_hits(hits, hits2);
		}
		sum_engine += best; sum_sight += best2;

		u32 blocked = 0, differ = 0; double t_card = 0;
		for (float v : cpu) blocked += v < .25f;
		if (card)
		{
			memcpy(up.p, rays.data(), rays.size() * 32); const u32 cb[4] = {u32(rays.size())}; memcpy(b[6].p, cb, 16); t_card = 1e30;
			for (u32 rep = 0; rep < 5; ++rep)
			{
				g.run([&](VkCommandBuffer q)
				{
					vkCmdResetQueryPool(q, g.stamps, 0, 2);
					VkBufferCopy r{0, 0, rays.size() * 32}; vkCmdCopyBuffer(q, up.b, b[4].b, 1, &r);
					VkMemoryBarrier m{VK_STRUCTURE_TYPE_MEMORY_BARRIER, 0, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT};
					vkCmdPipelineBarrier(q, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &m, 0, 0, 0, 0);
					vkCmdBindPipeline(q, VK_PIPELINE_BIND_POINT_COMPUTE, g.pipe); vkCmdBindDescriptorSets(q, VK_PIPELINE_BIND_POINT_COMPUTE, g.layout, 0, 1, &g.set, 0, 0);
					vkCmdWriteTimestamp(q, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, g.stamps, 0);
					vkCmdDispatch(q, u32(rays.size() + 63) / 64, 1, 1);
					vkCmdWriteTimestamp(q, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, g.stamps, 1);
					m.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT; m.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
					vkCmdPipelineBarrier(q, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &m, 0, 0, 0, 0);
					r.size = rays.size() * 8; vkCmdCopyBuffer(q, b[5].b, back.b, 1, &r);
				});
				uint64_t s[2]; VK(vkGetQueryPoolResults(g.dev, g.stamps, 0, 2, 16, s, 8, VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT));
				t_card = std::min(t_card, (s[1] - s[0]) * g.tick / 1000.);
			}
			const float* res = (const float*)back.p;
			for (size_t i = 0; i < rays.size(); ++i) differ += (res[i * 2] < .25f) != (cpu[i] < .25f) || res[i * 2] < 0;
		}
		all_rays += rays.size(); all_differ += differ;
		printf("%6u %7zu | %9.0f %7.2f | %11.0f %7.2f | %8.0f %7.4f | %7.1f%% %7u\n", people, rays.size(), best, best / rays.size(), best2, best2 / rays.size(), t_card, t_card / rays.size(), 100. * blocked / rays.size(), differ);
	}
	printf("one processor core: full query %.2f us a ray, ray_query_sight %.2f us, %u of its hit lists differ\n", sum_engine / all_rays, sum_sight / all_rays, all_sight);
	if (card) printf("%u of %u answers differ (%.4f %%)\n", all_differ, all_rays, 100. * all_differ / all_rays);
	return all_sight || (card && all_differ * 1000. > all_rays); // more than 0.1 % is an error
}
