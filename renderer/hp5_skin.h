#include "hp5_skin_vs.inc"
#include "hp5_skin_ps.inc"

// A second pass draws only the verified rigid-palette strips. Keep the
// original geometry and index stream, pairing poses by mesh and proximity.
struct SkinMotion {
  using Matrix = Camera::Matrix;
  struct Draw {
    D3D12_INDEX_BUFFER_VIEW indices;
    D3D12_GPU_VIRTUAL_ADDRESS vertices, constants;
    unsigned count, stride, vertexCount, swapIndex;
    Matrix vp, palette[55];
    bool matched;
    unsigned wind{};
    D3D12_GPU_VIRTUAL_ADDRESS positionsVB{};
    D3D12_GPU_VIRTUAL_ADDRESS oldPositions{};
    // Deforming meshes alternate between transient buffers and the
    // bind mesh. Keep XYZ + palette row, topology and immutable UVs.
    std::vector<uint32_t> positions, identity;
  };
  struct Params {
    Matrix vp, prior;
    float width, height, jx, jy;
    unsigned stride, vertexCount, swapIndex, hasPriorMesh;
    Matrix bones[55], oldBones[55];
  };
  static_assert(sizeof(Params)==7200);
  std::vector<Draw> current, previous;
  ComPtr<Resource> target;
  ComPtr<ID3D12DescriptorHeap> rt;
  ComPtr<ID3D12RootSignature> root;
  ComPtr<ID3D12PipelineState> pipeline;
  bool ready=false;
  unsigned savedVertices=0;
  void begin(bool continuous) {
    savedVertices=0;
    previous.clear();
    if(continuous) previous.swap(current);
    current.clear();
    ready=false;
  }
  static unsigned strideFor(uint64_t hash) {
    switch(hash) {
      case 0xbec91911864cac7fULL:
      case 0x851e6bbc1df76112ULL: return 32;
      case 0x36882a455ed9d1c1ULL:
      case 0x38ba0aeb5e48c627ULL: return 24;
      default: return 0;
    }
  }
  // b3 selects the guest wind deformation. Instanced meshes fetch
  // positions from vf1 and colour/normal from vf0.
  static unsigned windStride(uint64_t hash) {
    switch(hash) {
      case 0x26d2a6f75c75b70dULL: return 24;
      case 0xd924f14bce88d824ULL: return 32;
      case 0xe3d421e9c23340abULL: return 20;
      default: return 0;
    }
  }
  void capture(D3D12_INDEX_BUFFER_VIEW ib, D3D12_GPU_VIRTUAL_ADDRESS vb,
               unsigned count, unsigned stride, unsigned length, bool swap,
               const Matrix& vp, const void* palette, rex::IPhysicalMemory& memory, unsigned indexOffset, unsigned vertexOffset,
               unsigned wind, D3D12_GPU_VIRTUAL_ADDRESS positionsVB) {
    if(current.size()>=768 || count<3 || length<stride) return;
    auto& d=current.emplace_back();
    d.indices=ib; d.vertices=vb; d.count=count; d.stride=stride;
    d.vertexCount=length/stride; d.swapIndex=swap; d.vp=vp;
    if(wind){
      d.wind=wind;
      d.positionsVB=positionsVB;
      auto* constants=static_cast<const unsigned char*>(palette);
      std::memcpy(d.palette,constants+18*16,11*16);
      std::memcpy(reinterpret_cast<unsigned char*>(d.palette)+11*16,constants+254*16,2*16);
      return;
    }
    std::memcpy(d.palette,static_cast<const unsigned char*>(palette)+32*16,sizeof(d.palette));
    // Cloth, sleeves and faces can switch between bind and posed
    // buffers. Keep bounded snapshots without assuming a particular LOD.
    if(d.vertexCount>3072 || count>8192 || savedVertices+d.vertexCount>131072) return;
    savedVertices+=d.vertexCount;
    const unsigned words=stride/4;
    auto* v=rex::gpu::GetPhysicalForRead<uint32_t>(memory,vertexOffset,length);
    auto* indices=rex::gpu::GetPhysicalForRead<uint8_t>(memory,indexOffset,count*2);
    if(!v || !indices) return;
    d.positions.resize(d.vertexCount*4);
    d.identity.resize(d.vertexCount+(count+1)/2);
    for(unsigned i=0;i<d.vertexCount;i++){
      std::memcpy(&d.positions[i*4],v+i*words,16);
      d.identity[i]=v[(i+1)*words-1];
    }
    std::memcpy(&d.identity[d.vertexCount],indices,count*2);
  }
  static bool world(const Matrix& m){
    float norm=0;
    for(int i=0;i<3;i++) norm+=m.a[i][3]*m.a[i][3];
    return norm>.99f && norm<1.01f;
  }
  template<class Pool>
  void prepare(const Camera& camera, Pool& pool, uint64_t frame,
               unsigned w, unsigned h, float x, float y) {
    if(!camera.history || !camera.count) return;

    for(auto& d:current) {
      if(!world(d.vp)) continue;
      Draw* best=nullptr;
      float nearest=.36f, second=1.f;
      for(auto& p:previous) {
        if(p.wind!=d.wind || p.positionsVB!=d.positionsVB || p.matched || p.count!=d.count ||
           p.stride!=d.stride || p.vertexCount!=d.vertexCount ||
           !world(p.vp) || d.swapIndex!=p.swapIndex) continue;
        if(p.vertices!=d.vertices && d.positions.empty()) continue;
        if(!d.positions.empty() && p.identity!=d.identity) continue;
        float dist=0;
        for(int i=0;i<3;i++){
          float delta=d.palette[0].a[3][i]-p.palette[0].a[3][i];
          dist+=delta*delta;
        }
        if(best && dist==nearest && !std::memcmp(best->palette,p.palette,sizeof(Matrix))) continue;
        if(dist<nearest){second=nearest;nearest=dist;best=&p;}
        else if(dist<second) second=dist;
      }
      if(!best || second<nearest*2+.0001f) continue;
      Params data{d.vp,best->vp,float(w),float(h),x,y,d.stride,d.vertexCount,d.swapIndex,0,{},{}};
      // Match the world projection without moving the velocity viewport.
      for (auto& row : data.vp.a) {
        row[0] += row[3] * (2.f*x/float(w));
        row[1] -= row[3] * (2.f*y/float(h));
      }
      std::memcpy(data.bones,d.palette,sizeof(data.bones));
      std::memcpy(data.oldBones,best->palette,sizeof(data.oldBones));
      if(!d.positions.empty() && d.positions!=best->positions){
        const unsigned bytes=d.vertexCount*16;
        auto* upload=pool.Request(frame,bytes,256,nullptr,nullptr,&d.oldPositions);
        if(!upload) continue;
        std::memcpy(upload,best->positions.data(),bytes);
        data.hasPriorMesh=1;
      }
      if(d.wind){
        data.hasPriorMesh=d.wind;
        d.oldPositions=d.positionsVB;
      }
      auto* dst=pool.Request(frame,sizeof(data),256,nullptr,nullptr,&d.constants);
      if(!dst){d.constants=0;break;}
      std::memcpy(dst,&data,sizeof(data));
      best->matched=true;
      ready=true;
    }
  }
  bool init(ID3D12Device* device,const rex::gpu::d3d12::D3D12Provider& provider,unsigned w,unsigned h) {
    D3D12_RESOURCE_DESC desc{D3D12_RESOURCE_DIMENSION_TEXTURE2D,0,w,h,1,1,DXGI_FORMAT_R16G16_FLOAT,
      {1,0},D3D12_TEXTURE_LAYOUT_UNKNOWN,D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET};
    D3D12_HEAP_PROPERTIES props{D3D12_HEAP_TYPE_DEFAULT,D3D12_CPU_PAGE_PROPERTY_UNKNOWN,D3D12_MEMORY_POOL_UNKNOWN,1,1};
    D3D12_CLEAR_VALUE clear{};clear.Format=desc.Format;clear.Color[0]=65504.f;
    if(FAILED(device->CreateCommittedResource(&props,D3D12_HEAP_FLAG_NONE,&desc,read,&clear,IID_PPV_ARGS(&target))))return false;
    D3D12_DESCRIPTOR_HEAP_DESC hd{D3D12_DESCRIPTOR_HEAP_TYPE_RTV,1,D3D12_DESCRIPTOR_HEAP_FLAG_NONE,0};
    if(FAILED(device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&rt)))) return false;
    device->CreateRenderTargetView(target.Get(),nullptr,rt->GetCPUDescriptorHandleForHeapStart());
    D3D12_DESCRIPTOR_RANGE range{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,1,0,1};
    D3D12_ROOT_PARAMETER rp[4]{};
    rp[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV;
    rp[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_SRV;
    rp[1].ShaderVisibility=D3D12_SHADER_VISIBILITY_VERTEX;
    rp[2].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    rp[2].DescriptorTable={1,&range};rp[2].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
    rp[3]=rp[1];
    rp[3].Descriptor.ShaderRegister=2;
    D3D12_ROOT_SIGNATURE_DESC rd{4,rp,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_NONE};
    root.Attach(rex::gpu::d3d12::objects::CreateRootSignature(provider,rd));
    if(!root) return false;
    D3D12_GRAPHICS_PIPELINE_STATE_DESC ps{};
    ps.pRootSignature=root.Get();ps.VS={skinVS,sizeof(skinVS)};ps.PS={skinPS,sizeof(skinPS)};
    ps.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;
    ps.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;
    ps.RasterizerState.DepthClipEnable=TRUE;
    ps.BlendState.RenderTarget[0].RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;
    ps.SampleMask=UINT_MAX;ps.SampleDesc.Count=1;
    ps.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    ps.NumRenderTargets=1;ps.RTVFormats[0]=desc.Format;
    return SUCCEEDED(device->CreateGraphicsPipelineState(&ps,IID_PPV_ARGS(&pipeline)));
  }
  void draw(ID3D12GraphicsCommandList* cmd,D3D12_GPU_DESCRIPTOR_HANDLE table,
            unsigned w,unsigned h) {
    auto handle=rt->GetCPUDescriptorHandleForHeapStart();
    const float clear[]={65504.f,0,0,0};
    cmd->ClearRenderTargetView(handle,clear,0,nullptr);
    cmd->OMSetRenderTargets(1,&handle,FALSE,nullptr);
    cmd->SetGraphicsRootSignature(root.Get());cmd->SetPipelineState(pipeline.Get());
    cmd->SetGraphicsRootDescriptorTable(2,table);
    D3D12_VIEWPORT viewport{0,0,float(w),float(h),0,1};
    D3D12_RECT rect{0,0,LONG(w),LONG(h)};
    cmd->RSSetViewports(1,&viewport);cmd->RSSetScissorRects(1,&rect);
    cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    for(const auto& d:current) if(d.constants){
      cmd->SetGraphicsRootConstantBufferView(0,d.constants);
      cmd->SetGraphicsRootShaderResourceView(1,d.vertices);
      cmd->SetGraphicsRootShaderResourceView(3,d.oldPositions?d.oldPositions:d.vertices);
      cmd->IASetIndexBuffer(&d.indices);
      cmd->DrawIndexedInstanced(d.count,1,0,0,0);
    }
    cmd->OMSetRenderTargets(0,nullptr,FALSE,nullptr);
  }
};
