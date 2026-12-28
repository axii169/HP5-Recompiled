#include "hp5_post.inc"
static std::atomic_bool dialogueCamera{};
extern "C" __declspec(dllexport) void Hp5SetDialogueCamera(unsigned active) {
  dialogueCamera.store(active != 0, std::memory_order_relaxed);
}
static std::atomic_uint wantPost{};
extern "C" __declspec(dllexport) void Hp5SetPost(unsigned enabled) {
  wantPost.store(enabled & 10u);
}

// A second descriptor table keeps resolved world colour and all post effects
// out of the motion estimator and temporal-AA history.
struct WorldPost {
  ComPtr<ID3D12RootSignature> root;
  ComPtr<ID3D12DescriptorHeap> heap;
  ComPtr<ID3D12PipelineState> focus, combine;
  ComPtr<Resource> lens;
  bool hasFocus{};
  static constexpr unsigned dof=2, grade=8;
  struct Constants {
    unsigned w, h, flags, reset;
    float a, b, blend, pad, du, dv;
  };
  static_assert(sizeof(Constants)==40);
  bool init(ID3D12Device* device, const rex::gpu::d3d12::D3D12Provider& provider,
            Resource* scene, Resource* z, Resource* result) {
    D3D12_DESCRIPTOR_RANGE ranges[]={{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,2,0,0,0},
                                     {D3D12_DESCRIPTOR_RANGE_TYPE_UAV,2,0,0,2}};
    D3D12_ROOT_PARAMETER params[2]{};
    params[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[0].DescriptorTable={2,ranges};
    params[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    params[1].Constants={0,0,sizeof(Constants)/4};
    D3D12_STATIC_SAMPLER_DESC linear{};
    linear.Filter=D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT;
    linear.AddressU=linear.AddressV=linear.AddressW=D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    linear.ComparisonFunc=D3D12_COMPARISON_FUNC_ALWAYS;
    linear.MaxAnisotropy=1;
    D3D12_ROOT_SIGNATURE_DESC rd{2,params,1,&linear,D3D12_ROOT_SIGNATURE_FLAG_NONE};
    root.Attach(rex::gpu::d3d12::objects::CreateRootSignature(provider,rd));
    if (!root) return false;
    auto create=[&](auto& pso, const auto& code) {
      D3D12_COMPUTE_PIPELINE_STATE_DESC desc{};
      desc.pRootSignature=root.Get();
      desc.CS={code,sizeof(code)};
      return SUCCEEDED(device->CreateComputePipelineState(&desc,IID_PPV_ARGS(&pso)));
    };
    if (!create(focus,hp5autofocus) || !create(combine,hp5composite)) return false;
    auto allocate=[&](auto& texture, unsigned w, unsigned h, DXGI_FORMAT fmt) {
      D3D12_RESOURCE_DESC desc{D3D12_RESOURCE_DIMENSION_TEXTURE2D,0,w,h,1,1,fmt,{1,0},
                               D3D12_TEXTURE_LAYOUT_UNKNOWN,D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS};
      D3D12_HEAP_PROPERTIES props{D3D12_HEAP_TYPE_DEFAULT,D3D12_CPU_PAGE_PROPERTY_UNKNOWN,
                                  D3D12_MEMORY_POOL_UNKNOWN,1,1};
      return SUCCEEDED(device->CreateCommittedResource(&props,D3D12_HEAP_FLAG_NONE,&desc,read,
                                                       nullptr,IID_PPV_ARGS(&texture)));
    };
    if (!allocate(lens,1,1,DXGI_FORMAT_R32_FLOAT)) return false;
    D3D12_DESCRIPTOR_HEAP_DESC hd{D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,4,
                                   D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE,0};
    if (FAILED(device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&heap)))) return false;
    auto cpu=heap->GetCPUDescriptorHandleForHeapStart();
    auto inc=device->GetDescriptorHandleIncrementSize(hd.Type);
    D3D12_SHADER_RESOURCE_VIEW_DESC ds{};
    ds.Format=DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS;
    ds.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
    ds.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    ds.Texture2D.MipLevels=1;
    for (auto* src : {scene,z}) {
      device->CreateShaderResourceView(src,src==z ? &ds : nullptr,cpu);
      cpu.ptr+=inc;
    }
    for (auto* dst : {result,lens.Get()}) {
      device->CreateUnorderedAccessView(dst,nullptr,nullptr,cpu);
      cpu.ptr+=inc;
    }
    return true;
  }

  template<typename Transition>
  void render(ID3D12GraphicsCommandList* cmd, Transition transition, const Constants& info) {
    auto* table=heap.Get();
    cmd->SetDescriptorHeaps(1,&table);
    cmd->SetComputeRootSignature(root.Get());
    cmd->SetComputeRootDescriptorTable(0,heap->GetGPUDescriptorHandleForHeapStart());
    cmd->SetComputeRoot32BitConstants(1,sizeof(Constants)/4,&info,0);
    // The composite shader binds the focus UAV even with depth of field off.
    transition(cmd,lens.Get(),read,write);
    if (info.flags&dof) {
      cmd->SetPipelineState(focus.Get());
      cmd->Dispatch(1,1,1);
      D3D12_RESOURCE_BARRIER barrier{};
      barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_UAV;
      barrier.UAV.pResource=lens.Get();
      cmd->ResourceBarrier(1,&barrier);
    }
    cmd->SetPipelineState(combine.Get());
    cmd->Dispatch(info.w/8,info.h/8,1);
    transition(cmd,lens.Get(),write,read);
    hasFocus=(info.flags&dof)!=0;
  }
};
