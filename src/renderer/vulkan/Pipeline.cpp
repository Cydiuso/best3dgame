#include "renderer/vulkan/Pipeline.h"

#include "renderer/vulkan/VkCheck.h"

static VkShaderModule createShaderModule(VkDevice device, std::span<const uint32_t> spirv) {
    const VkShaderModuleCreateInfo ci{
        .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
        .codeSize = spirv.size_bytes(),
        .pCode = spirv.data(),
    };
    VkShaderModule module;
    VK_CHECK(vkCreateShaderModule(device, &ci, nullptr, &module));
    return module;
}

VkPipelineLayout createPipelineLayout(VkDevice device, uint32_t pushConstantBytes, VkDescriptorSetLayout setLayout) {
    return createPipelineLayout(device, pushConstantBytes,
                                setLayout ? std::span(&setLayout, 1) : std::span<const VkDescriptorSetLayout>());
}

VkPipelineLayout createPipelineLayout(VkDevice device, uint32_t pushConstantBytes,
                                      std::span<const VkDescriptorSetLayout> setLayouts) {
    const VkPushConstantRange range{
        .stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
        .offset = 0,
        .size = pushConstantBytes,
    };
    const VkPipelineLayoutCreateInfo ci{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .setLayoutCount = (uint32_t)setLayouts.size(),
        .pSetLayouts = setLayouts.data(),
        .pushConstantRangeCount = pushConstantBytes > 0 ? 1u : 0u, // (a range of no bytes is not allowed)
        .pPushConstantRanges = &range,
    };
    VkPipelineLayout layout;
    VK_CHECK(vkCreatePipelineLayout(device, &ci, nullptr, &layout));
    return layout;
}

VkPipeline createGraphicsPipeline(VkDevice device, const GraphicsPipelineDesc& desc) {
    VkShaderModule vert = createShaderModule(device, desc.vertexSpirv);
    const bool hasFragment = !desc.fragmentSpirv.empty();
    VkShaderModule frag = hasFragment ? createShaderModule(device, desc.fragmentSpirv) : VK_NULL_HANDLE;

    // Specialization constants (shaders that do not declare one ignore them):
    // 0 = alpha-to-coverage active (fragment shader only), 1 = simple shading (TargetFormat::simpleShading), 2 =
    // variant of the fragment shader (GraphicsPipelineDesc::shaderVariant; VkBool32 and int32_t have the same size)
    static_assert(sizeof(VkBool32) == sizeof(int32_t));
    const VkBool32 specValues[3] = {desc.alphaToCoverage && desc.target.samples != VK_SAMPLE_COUNT_1_BIT,
                                    desc.target.simpleShading, (VkBool32)desc.shaderVariant};
    const VkSpecializationMapEntry specEntries[3] = {
        {.constantID = 0, .offset = 0, .size = sizeof(VkBool32)},
        {.constantID = 1, .offset = sizeof(VkBool32), .size = sizeof(VkBool32)},
        {.constantID = 2, .offset = 2 * sizeof(VkBool32), .size = sizeof(int32_t)},
    };
    const VkSpecializationInfo fragmentSpec{
        .mapEntryCount = 3,
        .pMapEntries = specEntries,
        .dataSize = sizeof specValues,
        .pData = specValues,
    };
    const VkSpecializationInfo vertexSpec{
        .mapEntryCount = 2, // 1 and 2
        .pMapEntries = &specEntries[1],
        .dataSize = sizeof specValues,
        .pData = specValues,
    };

    const VkPipelineShaderStageCreateInfo stages[] = {
        {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
         .stage = VK_SHADER_STAGE_VERTEX_BIT,
         .module = vert,
         .pName = "main",
         .pSpecializationInfo = &vertexSpec},
        {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
         .stage = VK_SHADER_STAGE_FRAGMENT_BIT,
         .module = frag,
         .pName = "main",
         .pSpecializationInfo = &fragmentSpec},
    };

    const VkPipelineVertexInputStateCreateInfo vertexInput{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
        .vertexBindingDescriptionCount = (uint32_t)desc.vertexInput.bindings.size(),
        .pVertexBindingDescriptions = desc.vertexInput.bindings.data(),
        .vertexAttributeDescriptionCount = (uint32_t)desc.vertexInput.attributes.size(),
        .pVertexAttributeDescriptions = desc.vertexInput.attributes.data(),
    };
    const VkPipelineInputAssemblyStateCreateInfo inputAssembly{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
        .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,
    };
    const VkPipelineViewportStateCreateInfo viewport{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
        .viewportCount = 1,
        .scissorCount = 1,
    };
    const VkPipelineRasterizationStateCreateInfo rasterization{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
        .depthClampEnable = desc.depthClamp ? VK_TRUE : VK_FALSE,
        .polygonMode = VK_POLYGON_MODE_FILL,
        .cullMode = desc.cullMode,
        .frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE,
        .depthBiasEnable = desc.depthBiasConstant != 0.0f || desc.depthBiasSlope != 0.0f,
        .depthBiasConstantFactor = desc.depthBiasConstant,
        .depthBiasSlopeFactor = desc.depthBiasSlope,
        .lineWidth = 1.0f,
    };
    const VkPipelineMultisampleStateCreateInfo multisample{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
        .rasterizationSamples = desc.target.samples,
        .alphaToCoverageEnable = specValues[0],
    };

    const VkPipelineDepthStencilStateCreateInfo depthStencil{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
        .depthTestEnable = desc.depthTest ? VK_TRUE : VK_FALSE,
        .depthWriteEnable = desc.depthWrite ? VK_TRUE : VK_FALSE,
        // Camera images: reversed depth (perspectiveVk, 1 = near), so the larger value wins. Pure depth targets are the
        // shadow maps with a normal orthographic projection (0 = towards the sun): the smaller one there.
        .depthCompareOp = desc.depthEqual ? VK_COMPARE_OP_EQUAL
                          : desc.target.color == VK_FORMAT_UNDEFINED && !desc.cameraDepth ? VK_COMPARE_OP_LESS_OR_EQUAL
                                                                                          : VK_COMPARE_OP_GREATER_OR_EQUAL,
    };

    const VkColorComponentFlags rgba = desc.colorWrite ? VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                                             VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT
                                                       : VkColorComponentFlags(0);
    const VkPipelineColorBlendAttachmentState blend =
        desc.alphaBlend ? VkPipelineColorBlendAttachmentState{
                              .blendEnable = VK_TRUE,
                              .srcColorBlendFactor = desc.premultipliedAlpha || desc.transmittanceBlend
                                                         ? VK_BLEND_FACTOR_ONE
                                                         : VK_BLEND_FACTOR_SRC_ALPHA,
                              .dstColorBlendFactor = desc.transmittanceBlend ? VK_BLEND_FACTOR_SRC_ALPHA
                                                                             : VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
                              .colorBlendOp = VK_BLEND_OP_ADD,
                              .srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE,
                              .dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
                              .alphaBlendOp = VK_BLEND_OP_ADD,
                              .colorWriteMask = rgba,
                          }
                        : VkPipelineColorBlendAttachmentState{.colorWriteMask = rgba};
    const VkPipelineColorBlendStateCreateInfo colorBlend{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
        .attachmentCount = desc.target.color != VK_FORMAT_UNDEFINED ? 1u : 0u,
        .pAttachments = &blend,
    };

    const VkDynamicState dynamicStates[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    const VkPipelineDynamicStateCreateInfo dynamic{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
        .dynamicStateCount = (uint32_t)std::size(dynamicStates),
        .pDynamicStates = dynamicStates,
    };

    const VkPipelineRenderingCreateInfo rendering{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO,
        .colorAttachmentCount = desc.target.color != VK_FORMAT_UNDEFINED ? 1u : 0u,
        .pColorAttachmentFormats = &desc.target.color,
        .depthAttachmentFormat = desc.target.depth,
    };

    // Shading rate 2x2 fixed for this pipeline (no combination with rates per triangle or image area)
    const VkPipelineFragmentShadingRateStateCreateInfoKHR shadingRate{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_FRAGMENT_SHADING_RATE_STATE_CREATE_INFO_KHR,
        .pNext = &rendering,
        .fragmentSize = {2, 2},
        .combinerOps = {VK_FRAGMENT_SHADING_RATE_COMBINER_OP_KEEP_KHR, VK_FRAGMENT_SHADING_RATE_COMBINER_OP_KEEP_KHR},
    };
    const bool coarse = desc.coarseShading && desc.target.coarseShading;

    const VkGraphicsPipelineCreateInfo ci{
        .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
        .pNext = coarse ? (const void*)&shadingRate : (const void*)&rendering,
        .stageCount = hasFragment ? 2u : 1u,
        .pStages = stages,
        .pVertexInputState = &vertexInput,
        .pInputAssemblyState = &inputAssembly,
        .pViewportState = &viewport,
        .pRasterizationState = &rasterization,
        .pMultisampleState = &multisample,
        .pDepthStencilState = &depthStencil,
        .pColorBlendState = &colorBlend,
        .pDynamicState = &dynamic,
        .layout = desc.layout,
    };
    VkPipeline pipeline;
    VK_CHECK(vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &ci, nullptr, &pipeline));

    vkDestroyShaderModule(device, vert, nullptr);
    if (frag) vkDestroyShaderModule(device, frag, nullptr);
    return pipeline;
}
