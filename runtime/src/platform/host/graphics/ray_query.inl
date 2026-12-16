/* One BLAS containing this picture's opaque GX triangles, in camera space.
 * The instance transform is identity. Allocations grow with peak geometry;
 * wait() has completed the previous use before we overwrite mapped inputs. */
#define RT_FN(name) static PFN_vk##name name
RT_FN(CreateAccelerationStructureKHR);
RT_FN(DestroyAccelerationStructureKHR);
RT_FN(GetAccelerationStructureBuildSizesKHR);
RT_FN(GetAccelerationStructureDeviceAddressKHR);
RT_FN(CmdBuildAccelerationStructuresKHR);

struct Buffer {
    VkBuffer buffer;
    VkDeviceMemory memory;
    VkDeviceAddress address;
    VkDeviceSize size;
    void* mapped;
    void reserve(VkDeviceSize bytes, VkBufferUsageFlags usage, bool upload=false) {
        if (size >= bytes) return;
        if (mapped) vkUnmapMemory(dev,memory);
        if (buffer) {
            vkDestroyBuffer(dev,buffer,nullptr);
            vkFreeMemory(dev,memory,nullptr);
        }
        size = (bytes + 65535) & ~VkDeviceSize(65535);
        VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        bi.size = size;
        bi.usage = usage | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
        VK(vkCreateBuffer(dev,&bi,nullptr,&buffer));
        VkMemoryRequirements req;
        vkGetBufferMemoryRequirements(dev,buffer,&req);
        VkMemoryAllocateFlagsInfo flags{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO};
        flags.flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT;
        VkMemoryPropertyFlags want = upload ? VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT :
                                               VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
        VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,&flags,req.size,memoryType(req.memoryTypeBits,want)};
        VK(vkAllocateMemory(dev,&ai,nullptr,&memory));
        VK(vkBindBufferMemory(dev,buffer,memory,0));
        VkBufferDeviceAddressInfo info{VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO,nullptr,buffer};
        address = vkGetBufferDeviceAddress(dev,&info);
        if (upload) VK(vkMapMemory(dev,memory,0,size,0,&mapped));
    }
};

static VkPipeline rtPipeline;
static VkPipelineLayout rtLayout;
static VkDescriptorSet rtSet;
static VkDeviceSize alignment;
static Buffer vertices, instances;
static void makePipeline() {
#define PROC(name) name=(PFN_vk##name)vkGetDeviceProcAddr(dev,"vk" #name); CHECK(name)
    PROC(CreateAccelerationStructureKHR);
    PROC(DestroyAccelerationStructureKHR);
    PROC(GetAccelerationStructureBuildSizesKHR);
    PROC(GetAccelerationStructureDeviceAddressKHR);
    PROC(CmdBuildAccelerationStructuresKHR);
    VkPhysicalDeviceAccelerationStructurePropertiesKHR asp{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR};
    VkPhysicalDeviceProperties2 props{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2,&asp};
    vkGetPhysicalDeviceProperties2(gpu,&props);
    alignment = asp.minAccelerationStructureScratchOffsetAlignment;
    VkDescriptorSetLayoutBinding binding[3]{};
    for (uint32_t i=0;i<3;i++)
        binding[i] = {i,i ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR,1,VK_SHADER_STAGE_COMPUTE_BIT};
    VkDescriptorSetLayoutCreateInfo ci{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    ci.bindingCount = 3;
    ci.pBindings = binding;
    VkDescriptorSetLayout layout;
    VK(vkCreateDescriptorSetLayout(dev,&ci,nullptr,&layout));
    VkDescriptorPoolSize sizes[] = {{VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,2},{VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR,1}};
    VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pi.maxSets = 1;
    pi.poolSizeCount = 2;
    pi.pPoolSizes = sizes;
    VkDescriptorPool dp;
    VK(vkCreateDescriptorPool(dev,&pi,nullptr,&dp));
    VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,nullptr,dp,1,&layout};
    VK(vkAllocateDescriptorSets(dev,&ai,&rtSet));
    VkPushConstantRange range{VK_SHADER_STAGE_COMPUTE_BIT,0,64};
    VkPipelineLayoutCreateInfo li{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    li.setLayoutCount = li.pushConstantRangeCount = 1;
    li.pSetLayouts = &layout;
    li.pPushConstantRanges = &range;
    VK(vkCreatePipelineLayout(dev,&li,nullptr,&rtLayout));
    vkDestroyDescriptorSetLayout(dev,layout,nullptr);
    static const uint32_t code[] =
#include "contact.inc"
    ;
    VkShaderModuleCreateInfo sm{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,nullptr,0,sizeof code,code};
    VkShaderModule shader;
    VK(vkCreateShaderModule(dev,&sm,nullptr,&shader));
    VkComputePipelineCreateInfo pipeline{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    pipeline.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,nullptr,0,VK_SHADER_STAGE_COMPUTE_BIT,shader,"main"};
    pipeline.layout = rtLayout;
    VK(vkCreateComputePipelines(dev,VK_NULL_HANDLE,1,&pipeline,nullptr,&rtPipeline));
    vkDestroyShaderModule(dev,shader,nullptr);
}

struct Accel {
    VkAccelerationStructureKHR handle;
    Buffer storage, scratch;
    void build(VkAccelerationStructureGeometryKHR& geom,uint32_t count,VkAccelerationStructureTypeKHR type) {
        VkAccelerationStructureBuildGeometryInfoKHR build{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR};
        build.type = type;
        build.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT_KHR;
        build.geometryCount = 1;
        build.pGeometries = &geom;
        VkAccelerationStructureBuildSizesInfoKHR sizes{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR};
        GetAccelerationStructureBuildSizesKHR(dev,VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR,&build,&count,&sizes);
        if (sizes.accelerationStructureSize > storage.size) {
            if (handle) DestroyAccelerationStructureKHR(dev,handle,nullptr);
            storage.reserve(sizes.accelerationStructureSize,VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR);
            VkAccelerationStructureCreateInfoKHR ci{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR};
            ci.type = type;
            ci.buffer = storage.buffer;
            ci.size = storage.size;
            VK(CreateAccelerationStructureKHR(dev,&ci,nullptr,&handle));
        }
        scratch.reserve(sizes.buildScratchSize+alignment,VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        build.scratchData.deviceAddress = (scratch.address + alignment - 1) & ~(alignment-1);
        build.dstAccelerationStructure = handle;
        VkAccelerationStructureBuildRangeInfoKHR range{count};
        const auto* ranges = &range;
        CmdBuildAccelerationStructuresKHR(cmd,1,&build,&ranges);
        VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER,nullptr,
            VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR,VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR};
        vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
            VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
            0,1,&barrier,0,nullptr,0,nullptr);
    }
};

static void trace(const RrPicture& p) {
    if (!rtPipeline) makePipeline();
    static Accel blas, tlas;
    constexpr auto input = VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR;
    VkDeviceSize bytes = p.count*9ull*sizeof(float);
    vertices.reserve(bytes,input,true);
    memcpy(vertices.mapped,p.triangles,bytes);
    VkAccelerationStructureGeometryKHR geom{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR};
    geom.geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR;
    geom.flags = VK_GEOMETRY_OPAQUE_BIT_KHR;
    auto& tri = geom.geometry.triangles;
    tri.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR;
    tri.vertexFormat = VK_FORMAT_R32G32B32_SFLOAT;
    tri.vertexData.deviceAddress = vertices.address;
    tri.vertexStride = 12;
    tri.maxVertex = p.count*3-1;
    tri.indexType = VK_INDEX_TYPE_NONE_KHR;
    blas.build(geom,p.count,VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR);
    VkAccelerationStructureInstanceKHR inst{};
    for(int i=0;i<3;i++) inst.transform.matrix[i][i] = 1;
    inst.mask = 255;
    VkAccelerationStructureDeviceAddressInfoKHR addr{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR,nullptr,blas.handle};
    inst.accelerationStructureReference = GetAccelerationStructureDeviceAddressKHR(dev,&addr);
    instances.reserve(sizeof inst,input,true);
    memcpy(instances.mapped,&inst,sizeof inst);
    VkAccelerationStructureGeometryKHR top{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR};
    top.geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR;
    top.geometry.instances.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR;
    top.geometry.instances.data.deviceAddress = instances.address;
    tlas.build(top,1,VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR);
    VkWriteDescriptorSetAccelerationStructureKHR as{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR,nullptr,1,&tlas.handle};
    VkWriteDescriptorSet writes[3]{};
    VkDescriptorImageInfo views[2]{};
    for(uint32_t i=0;i<3;i++) {
        auto& d = writes[i];
        d.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        d.dstSet = rtSet;
        d.dstBinding = i;
        d.descriptorCount = 1;
        d.descriptorType = i ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
        if (!i) d.pNext = &as;
        else {
            views[i-1] = {VK_NULL_HANDLE,images[i==1?0:2].view,VK_IMAGE_LAYOUT_GENERAL};
            d.pImageInfo = &views[i-1];
        }
    }
    vkUpdateDescriptorSets(dev,3,writes,0,nullptr);
    vkCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,rtPipeline);
    vkCmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,rtLayout,0,1,&rtSet,0,nullptr);
    float camera[16];
    memcpy(camera,p.projection,16);
    memcpy(camera+4,p.depth,16);
    memcpy(camera+8,p.sun,16);
    camera[12]=p.shadows; camera[13]=p.ao; camera[14]=p.jitter[0]; camera[15]=p.jitter[1];
    vkCmdPushConstants(cmd,rtLayout,VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof camera,camera);
    vkCmdDispatch(cmd,(width+29)/30,(height+29)/30,1);
    images[0].barrier(VK_IMAGE_LAYOUT_GENERAL,VK_IMAGE_LAYOUT_GENERAL,family,family);
    static unsigned n;
    if (n++%600==0) report("[vk] ray query %u triangles, shadows %.2f, AO %.2f, air %.2f",p.count,p.shadows,p.ao,p.sun[3]<0?-p.sun[3]:0.0f);
}
