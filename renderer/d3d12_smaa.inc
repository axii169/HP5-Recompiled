// Included by the ReXGlue D3D12 command processor.
bool D3D12CommandProcessor::InitializeSmaa() {
  auto& provider = GetD3D12Provider();
  D3D12_DESCRIPTOR_RANGE ranges[6]{};
  D3D12_ROOT_PARAMETER parameters[7]{};
  parameters[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
  parameters[0].Constants.Num32BitValues = 4;
  for (u32 i = 0; i < 6; ++i) {
    ranges[i].RangeType = i == 0 ? D3D12_DESCRIPTOR_RANGE_TYPE_UAV : D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    ranges[i].NumDescriptors = 1;
    ranges[i].BaseShaderRegister = i ? i - 1 : 0;
    parameters[i + 1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    parameters[i + 1].DescriptorTable = {1, &ranges[i]};
  }
  D3D12_STATIC_SAMPLER_DESC samplers[2]{};
  for (u32 i = 0; i < 2; ++i) {
    samplers[i].Filter = i ? D3D12_FILTER_MIN_MAG_MIP_POINT : D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT;
    samplers[i].AddressU = samplers[i].AddressV = samplers[i].AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    samplers[i].MaxAnisotropy = 1;
    samplers[i].ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
    samplers[i].ShaderRegister = i;
  }
  D3D12_ROOT_SIGNATURE_DESC root_desc{};
  root_desc.NumParameters = 7;
  root_desc.pParameters = parameters;
  root_desc.NumStaticSamplers = 2;
  root_desc.pStaticSamplers = samplers;
  smaa_root_.Attach(gpu::d3d12::objects::CreateRootSignature(provider, root_desc));
  if (!smaa_root_) return false;

  const std::span<const BYTE> shaders[]{shaders::kSmaaEdgesCS, shaders::kSmaaWeightsCS, shaders::kSmaaBlendCS};
  for (u32 i = 0; i < 3; ++i) {
    smaa_pipelines_[i].Attach(gpu::d3d12::objects::CreateComputePipeline(
        provider.GetDevice(), shaders[i].data(), shaders[i].size(), smaa_root_.Get()));
    if (!smaa_pipelines_[i]) return false;
  }
  return true;
}

bool D3D12CommandProcessor::PrepareSmaa(u32 width, u32 height) {
  if (!smaa_pipelines_[2]) return false;
  ID3D12Device* device = GetD3D12Provider().GetDevice();
  const auto texture_desc = [](u32 w, u32 h, DXGI_FORMAT format, D3D12_RESOURCE_FLAGS flags) {
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width = w;
    desc.Height = h;
    desc.DepthOrArraySize = desc.MipLevels = 1;
    desc.Format = format;
    desc.SampleDesc.Count = 1;
    desc.Flags = flags;
    return desc;
  };
  const auto create_texture = [&](const D3D12_RESOURCE_DESC& desc, D3D12_RESOURCE_STATES state,
                                  ID3D12Resource** resource) {
    return SUCCEEDED(device->CreateCommittedResource(&gpu::d3d12::objects::kHeapPropertiesDefault,
        D3D12_HEAP_FLAG_NONE, &desc, state, nullptr, IID_PPV_ARGS(resource)));
  };
  struct Lookup {
    u32 width;
    u32 height;
    u32 pitch;
    DXGI_FORMAT format;
    const u8* bytes;
  };
  const Lookup lookups[]{
      {AREATEX_WIDTH, AREATEX_HEIGHT, AREATEX_PITCH, DXGI_FORMAT_R8G8_UNORM, shaders::areaTexBytes},
      {SEARCHTEX_WIDTH, SEARCHTEX_HEIGHT, SEARCHTEX_PITCH, DXGI_FORMAT_R8_UNORM, shaders::searchTexBytes},
  };
  for (u32 i = 0; i < 2; ++i) {
    if (smaa_lookup_[i]) continue;
    const auto& lookup = lookups[i];
    const auto desc = texture_desc(lookup.width, lookup.height, lookup.format, D3D12_RESOURCE_FLAG_NONE);
    Microsoft::WRL::ComPtr<ID3D12Resource> lookup_texture;
    if (!create_texture(desc, D3D12_RESOURCE_STATE_COPY_DEST, lookup_texture.GetAddressOf())) return false;
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint;
    u64 upload_size;
    device->GetCopyableFootprints(&desc, 0, 1, 0, &footprint, nullptr, nullptr, &upload_size);
    D3D12_RESOURCE_DESC upload_desc{};
    upload_desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    upload_desc.Width = upload_size;
    upload_desc.Height = upload_desc.DepthOrArraySize = upload_desc.MipLevels = upload_desc.SampleDesc.Count = 1;
    upload_desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    Microsoft::WRL::ComPtr<ID3D12Resource> upload;
    if (FAILED(device->CreateCommittedResource(&gpu::d3d12::objects::kHeapPropertiesUpload,
        D3D12_HEAP_FLAG_NONE, &upload_desc, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
        IID_PPV_ARGS(upload.GetAddressOf())))) return false;
    void* data;
    const D3D12_RANGE no_read{};
    if (FAILED(upload->Map(0, &no_read, &data))) return false;
    for (u32 row = 0; row < lookup.height; ++row) {
      std::memcpy(static_cast<u8*>(data) + footprint.Offset + row * footprint.Footprint.RowPitch,
                  lookup.bytes + row * lookup.pitch, lookup.pitch);
    }
    upload->Unmap(0, nullptr);
    D3D12_TEXTURE_COPY_LOCATION source{};
    source.pResource = upload.Get();
    source.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    source.PlacedFootprint = footprint;
    D3D12_TEXTURE_COPY_LOCATION dest{};
    dest.pResource = lookup_texture.Get();
    dest.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    SubmitBarriers();
    deferred_command_list_.D3DCopyTextureRegion(&dest, 0, 0, 0, &source, nullptr);
    PushTransitionBarrier(lookup_texture.Get(), D3D12_RESOURCE_STATE_COPY_DEST,
                          D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    resources_for_deletion_.emplace_back(submission_current_, upload.Detach());
    smaa_lookup_[i] = std::move(lookup_texture);
  }

  if (smaa_width_ == width && smaa_height_ == height) return true;
  const auto scratch_desc = texture_desc(width, height, DXGI_FORMAT_R8G8B8A8_UNORM,
                                        D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
  Microsoft::WRL::ComPtr<ID3D12Resource> scratch[2];
  for (auto& texture : scratch) {
    if (!create_texture(scratch_desc, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                        texture.GetAddressOf())) return false;
  }
  for (u32 i = 0; i < 2; ++i) {
    if (smaa_scratch_[i]) {
      resources_for_deletion_.emplace_back(submission_current_, smaa_scratch_[i].Detach());
    }
    smaa_scratch_[i] = std::move(scratch[i]);
  }
  smaa_width_ = width;
  smaa_height_ = height;
  return true;
}

void D3D12CommandProcessor::DispatchSmaa(
    ID3D12Resource* source, ID3D12Resource* dest, u32 width, u32 height,
    const gpu::d3d12::objects::DescriptorCPUGPUHandlePair* views) {
  ID3D12Device* device = GetD3D12Provider().GetDevice();
  ID3D12Resource* inputs[]{source, smaa_scratch_[0].Get(), smaa_scratch_[1].Get(),
                          smaa_lookup_[0].Get(), smaa_lookup_[1].Get()};
  ID3D12Resource* outputs[]{smaa_scratch_[0].Get(), smaa_scratch_[1].Get(), dest};
  D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
  srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
  srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
  srv.Texture2D.MipLevels = 1;
  deferred_command_list_.D3DSetComputeRootSignature(smaa_root_.Get());
  const FXAAConstants constants{{width, height}, {1.0f / width, 1.0f / height}};
  deferred_command_list_.D3DSetComputeRoot32BitConstants(0, 4, &constants, 0);
  for (u32 i = 0; i < 5; ++i) {
    srv.Format = inputs[i]->GetDesc().Format;
    device->CreateShaderResourceView(inputs[i], &srv, views[i].first);
    deferred_command_list_.D3DSetComputeRootDescriptorTable(i + 2, views[i].second);
  }
  D3D12_UNORDERED_ACCESS_VIEW_DESC uav{};
  uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
  for (u32 pass = 0; pass < 3; ++pass) {
    auto* output = outputs[pass];
    const auto initial = pass == 2 ? gpu::d3d12::D3D12Presenter::kGuestOutputInternalState
                                   : D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    uav.Format = output->GetDesc().Format;
    device->CreateUnorderedAccessView(output, nullptr, &uav, views[5 + pass].first);
    deferred_command_list_.D3DSetComputeRootDescriptorTable(1, views[5 + pass].second);
    SetExternalPipeline(smaa_pipelines_[pass].Get());
    PushTransitionBarrier(output, initial, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    SubmitBarriers();
    deferred_command_list_.D3DDispatch((width + 15) / 16, (height + 7) / 8, 1);
    PushTransitionBarrier(output, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, initial);
  }
}

