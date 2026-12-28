#pragma once
#include <filesystem>
#include <chrono>
#include <wrl/client.h>
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Weverything"
#include "../../../../../taa/ffx-api/include/ffx_api/ffx_api_loader.h"
#include "../../../../../taa/ffx-api/include/ffx_api/ffx_upscale.h"
#include "../../../../../taa/ffx-api/include/ffx_api/dx12/ffx_api_dx12.h"
#include "../../../../../taa/DLSS-main/include/nvsdk_ngx_helpers.h"
#pragma clang diagnostic pop
#ifdef _DEBUG
#pragma comment(lib, "../../local/taa/DLSS-main/lib/Windows_x86_64/x64/nvsdk_ngx_d_dbg.lib")
#else
#pragma comment(lib, "../../local/taa/DLSS-main/lib/Windows_x86_64/x64/nvsdk_ngx_d.lib")
#endif
#pragma comment(lib, "dxgi.lib")
namespace hp5aa {
static bool success(NVSDK_NGX_Result code){return (unsigned(code)&0xfff00000u)!=unsigned(NVSDK_NGX_Result_Fail);}
#include "hp5_flow.inc"
#include "hp5_sharp.inc"
#include "hp5_gtao.inc"
#include "hp5_glyph.h"
static std::atomic_bool wantGTAO{};
extern "C" __declspec(dllexport) void Hp5SetGTAO(unsigned enabled){wantGTAO.store(enabled!=0);}
using Microsoft::WRL::ComPtr;
using Resource=ID3D12Resource;
using State=D3D12_RESOURCE_STATES;
constexpr State read=D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
constexpr State write=D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
static std::atomic_uint caps{};
extern "C" __declspec(dllexport) unsigned Hp5NativeAA(){return caps.load();}
#include "hp5_camera.h"
#include "hp5_skin.h"
#include "hp5_post.h"
struct Pipeline {
 bool parchment{};
 WorldPost post;
 unsigned effects{}, drawFilter{};
 bool sawGlow{};
 bool postFailed{};
 bool active() const { return !parchment && (mode || gtao || effects); }
 Camera camera;
 SkinMotion skin;
 ID3D12Device* dev{};
 HMODULE amd{};
 ffxFunctions api{};
 ffxContext fsr{};
 bool ngx{};
 NVSDK_NGX_Parameter* params{};
 NVSDK_NGX_Handle* dl{};
 ComPtr<ID3D12RootSignature> root;
 ComPtr<ID3D12PipelineState> flow,sharpPSO,aoPSO;
 ComPtr<ID3D12RootSignature> sharpRoot;
 ComPtr<ID3D12DescriptorHeap> heap;
 ComPtr<Resource> color,depth,velocity,mask,previous,out;
 Resource *scene{}, *z{};
 unsigned w{},h{},mode{},last{},draws{},phase{};
 bool pending{},used{},jitter{},gtao{},aoActive{};
 float x{},y{},px{},py{};
 std::chrono::steady_clock::time_point time{};
 void init(ID3D12Device* d,unsigned width,unsigned height){
   dev=d;w=width;h=height;
   wchar_t exe[32768]{};
   GetModuleFileNameW(nullptr,exe,32768);
   auto dir=std::filesystem::path(exe).parent_path();
   amd=LoadLibraryExW((dir/L"amd_fidelityfx_dx12.dll").c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
   if(amd){
     ffxLoadFunctions(&api,amd);
     if(api.CreateContext && api.Dispatch && api.DestroyContext) caps.fetch_or(1);
   }
   ComPtr<IDXGIFactory4> factory;
   ComPtr<IDXGIAdapter1> adapter;
   DXGI_ADAPTER_DESC1 desc{};
   if(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))) &&
      SUCCEEDED(factory->EnumAdapterByLuid(d->GetAdapterLuid(),IID_PPV_ARGS(&adapter))) &&
      SUCCEEDED(adapter->GetDesc1(&desc)) && desc.VendorId==0x10de && wcsstr(desc.Description,L"RTX") &&
      GetFileAttributesW((dir/L"nvngx_dlss.dll").c_str())!=INVALID_FILE_ATTRIBUTES){
     auto cache=dir/L"cache"/L"ngx";
     std::error_code ec;
     std::filesystem::create_directories(cache,ec);
     if(!ec) ngx=success(NVSDK_NGX_D3D12_Init_with_ProjectID(
       "8d7f0d95-62e8-407a-b11a-2db01774cbbe",NVSDK_NGX_ENGINE_TYPE_CUSTOM,"0.6",cache.c_str(),d));
     int available=0;
     if(ngx && success(NVSDK_NGX_D3D12_GetCapabilityParameters(&params)) &&
        success(params->Get(NVSDK_NGX_Parameter_SuperSampling_Available,&available)) && available)
       caps.fetch_or(2);
   }
   REXGPU_INFO("HP5 native AA caps {} size {}x{}",caps.load(),w,h);
 }
 void shutdown(){
   caps.store(0);
   if(dl) NVSDK_NGX_D3D12_ReleaseFeature(dl);
   if(params) NVSDK_NGX_D3D12_DestroyParameters(params);
   if(ngx) NVSDK_NGX_D3D12_Shutdown1(dev);
   if(fsr) api.DestroyContext(&fsr,nullptr);
   if(amd) FreeLibrary(amd);
   *this=Pipeline{};
 }
 bool texture(ComPtr<Resource>& r,DXGI_FORMAT fmt){
   D3D12_RESOURCE_DESC desc{D3D12_RESOURCE_DIMENSION_TEXTURE2D,0,w,h,1,1,fmt,{1,0},D3D12_TEXTURE_LAYOUT_UNKNOWN,D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS};
   D3D12_HEAP_PROPERTIES props{D3D12_HEAP_TYPE_DEFAULT,D3D12_CPU_PAGE_PROPERTY_UNKNOWN,D3D12_MEMORY_POOL_UNKNOWN,1,1};
   return SUCCEEDED(dev->CreateCommittedResource(&props,D3D12_HEAP_FLAG_NONE,&desc,read,nullptr,IID_PPV_ARGS(&r)));
 }
 bool initSharp(const rex::gpu::d3d12::D3D12Provider& provider){
   D3D12_DESCRIPTOR_RANGE ranges[]={{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,0,0,0},{D3D12_DESCRIPTOR_RANGE_TYPE_UAV,1,0,0,1}};
   D3D12_ROOT_PARAMETER rp[2]{};
   rp[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
   rp[0].DescriptorTable={2,ranges};
   rp[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
   rp[1].Constants={0,0,3};
   D3D12_ROOT_SIGNATURE_DESC rd{2,rp,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_NONE};
   sharpRoot.Attach(rex::gpu::d3d12::objects::CreateRootSignature(provider,rd));
   if(!sharpRoot) return false;
   D3D12_COMPUTE_PIPELINE_STATE_DESC ps{};
   ps.pRootSignature=sharpRoot.Get();ps.CS={hp5sharp,sizeof(hp5sharp)};
   return SUCCEEDED(dev->CreateComputePipelineState(&ps,IID_PPV_ARGS(&sharpPSO)));
 }
 bool setup(const rex::gpu::d3d12::D3D12Provider& provider){
   if(flow) return true;
   if(!initSharp(provider)) REXGPU_WARN("HP5 sharpness unavailable");
   if(!skin.init(dev,provider,w,h)) REXGPU_WARN("HP5 skeleton pipeline unavailable, using camera motion");
   if(!texture(color,DXGI_FORMAT_R8G8B8A8_UNORM)||!texture(previous,DXGI_FORMAT_R8G8B8A8_UNORM)||
      !texture(out,DXGI_FORMAT_R8G8B8A8_UNORM)||!texture(depth,DXGI_FORMAT_R32_FLOAT)||
      !texture(velocity,DXGI_FORMAT_R16G16_FLOAT)||!texture(mask,DXGI_FORMAT_R8_UNORM)) return false;
   D3D12_DESCRIPTOR_HEAP_DESC hd{D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,10,D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE,0};
   if(FAILED(dev->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&heap)))) return false;
   D3D12_DESCRIPTOR_RANGE ranges[]={{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,3,0,0,0},{D3D12_DESCRIPTOR_RANGE_TYPE_UAV,4,0,0,3},{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,3,0,7}};
   D3D12_ROOT_PARAMETER rp[2]{};
   rp[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
   rp[0].DescriptorTable={3,ranges};
   rp[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
   rp[1].Constants={0,0,24};
   D3D12_ROOT_SIGNATURE_DESC rd{2,rp,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_NONE};
   root.Attach(rex::gpu::d3d12::objects::CreateRootSignature(provider,rd));
   if(!root) return false;
   D3D12_COMPUTE_PIPELINE_STATE_DESC ps{};
   ps.pRootSignature=root.Get();
   ps.CS={hp5gtao,sizeof(hp5gtao)};
   if(FAILED(dev->CreateComputePipelineState(&ps,IID_PPV_ARGS(&aoPSO)))) REXGPU_WARN("HP5 GTAO shader unavailable");
   ps.CS={hp5flow,sizeof(hp5flow)};
   return SUCCEEDED(dev->CreateComputePipelineState(&ps,IID_PPV_ARGS(&flow)));
 }
 static void transition(ID3D12GraphicsCommandList* cmd,Resource* r,State before,State after){
   D3D12_RESOURCE_BARRIER b{};
   b.Transition={r,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,before,after};
   cmd->ResourceBarrier(1,&b);
 }
 bool evaluate(ID3D12GraphicsCommandList* cmd,bool reset,float ms){
   if(mode==1){
     if(!fsr){
       ffxCreateBackendDX12Desc backend{};
       backend.header.type=FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_DX12;backend.device=dev;
       ffxCreateContextDescUpscale c{};
       c.header.type=FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE;c.header.pNext=&backend.header;
       c.flags=FFX_UPSCALE_ENABLE_DEPTH_INVERTED|FFX_UPSCALE_ENABLE_AUTO_EXPOSURE|FFX_UPSCALE_ENABLE_NON_LINEAR_COLORSPACE;
       c.maxRenderSize=c.maxUpscaleSize={w,h};
       if(api.CreateContext(&fsr,&c.header,nullptr)) return false;
     }
     ffxDispatchDescUpscale p{};
     p.header.type=FFX_API_DISPATCH_DESC_TYPE_UPSCALE;
     p.commandList=cmd;p.color=ffxApiGetResourceDX12(color.Get());p.depth=ffxApiGetResourceDX12(depth.Get());
     p.motionVectors=ffxApiGetResourceDX12(velocity.Get());p.reactive=ffxApiGetResourceDX12(mask.Get());
     p.output=ffxApiGetResourceDX12(out.Get(),FFX_API_RESOURCE_STATE_UNORDERED_ACCESS);
     p.jitterOffset={x,y};p.motionVectorScale={1,1};p.renderSize=p.upscaleSize={w,h};
     p.frameTimeDelta=ms;p.preExposure=1;p.reset=reset;
     p.cameraNear=1000.f;p.cameraFar=.1f;p.cameraFovAngleVertical=camera.fov;p.viewSpaceToMetersFactor=1;
     return api.Dispatch(&fsr,&p.header)==0;
   }
   if(!dl){
     NVSDK_NGX_DLSS_Create_Params c{};
     c.Feature.InWidth=c.Feature.InTargetWidth=w;c.Feature.InHeight=c.Feature.InTargetHeight=h;
     c.Feature.InPerfQualityValue=NVSDK_NGX_PerfQuality_Value_DLAA;
     c.InFeatureCreateFlags=NVSDK_NGX_DLSS_Feature_Flags_DepthInverted|NVSDK_NGX_DLSS_Feature_Flags_AutoExposure;
     if(!success(NGX_D3D12_CREATE_DLSS_EXT(cmd,1,1,&dl,params,&c))) return false;
   }
   NVSDK_NGX_D3D12_DLSS_Eval_Params p{};
   p.Feature.pInColor=color.Get();p.Feature.pInOutput=out.Get();p.pInDepth=depth.Get();
   p.pInMotionVectors=velocity.Get();p.InJitterOffsetX=x;p.InJitterOffsetY=y;
   p.InRenderSubrectDimensions={w,h};p.InReset=reset;p.InMVScaleX=p.InMVScaleY=1;
   p.pInBiasCurrentColorMask=mask.Get();
   return success(NGX_D3D12_EVALUATE_DLSS_EXT(cmd,dl,params,&p));
 }
 ComPtr<Resource> boundScene,boundZ;
 void run(ID3D12GraphicsCommandList* cmd,const rex::gpu::d3d12::D3D12Provider& provider){
   pending=false;
   if(!setup(provider)){REXGPU_ERROR("HP5 native AA resource creation failed");caps.store(0);return;}
   if(!boundScene){
     post=WorldPost{};
     postFailed=false;
     boundScene=scene;boundZ=z;
     auto cpu=heap->GetCPUDescriptorHandleForHeapStart();
     auto inc=dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
     dev->CreateShaderResourceView(scene,nullptr,cpu);cpu.ptr+=inc;
     D3D12_SHADER_RESOURCE_VIEW_DESC ds{};
     ds.Format=DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS;ds.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
     ds.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;ds.Texture2D.MipLevels=1;
     dev->CreateShaderResourceView(z,&ds,cpu);cpu.ptr+=inc;
     dev->CreateShaderResourceView(previous.Get(),nullptr,cpu);cpu.ptr+=inc;
     auto skinHandle=cpu;skinHandle.ptr+=4*inc;
     auto extra=skinHandle; extra.ptr+=inc;
     dev->CreateShaderResourceView(out.Get(),nullptr,extra);extra.ptr+=inc;
     dev->CreateUnorderedAccessView(color.Get(),nullptr,nullptr,extra);
     if(skin.pipeline) dev->CreateShaderResourceView(skin.target.Get(),nullptr,skinHandle);
     else dev->CreateShaderResourceView(previous.Get(),nullptr,skinHandle);
     for(auto* r:{color.Get(),depth.Get(),velocity.Get(),mask.Get()}){
       dev->CreateUnorderedAccessView(r,nullptr,nullptr,cpu);cpu.ptr+=inc;
     }
   }
   if(boundScene.Get()!=scene||boundZ.Get()!=z) return;
   if(last!=mode || !mode) x=y=0;
   if(effects && !post.heap && !postFailed){
     if(!post.init(dev,provider,scene,z,color.Get())){
       REXGPU_ERROR("HP5 world post-processing unavailable");
       postFailed=true;
     } else REXGPU_INFO("HP5 world post-processing active {}x{}",w,h);
   }
   auto now=std::chrono::steady_clock::now();
   float ms=std::chrono::duration<float,std::milli>(now-time).count();time=now;
   bool reset=camera.finish(mode!=last||ms>100);
   transition(cmd,scene,D3D12_RESOURCE_STATE_RENDER_TARGET,read);
   transition(cmd,z,D3D12_RESOURCE_STATE_DEPTH_WRITE,read);
   auto* descriptors=heap.Get();cmd->SetDescriptorHeaps(1,&descriptors);
   transition(cmd,color.Get(),read,write);
   // Use the scene projection (including viewport depth remapping), never
   // a guessed depth range. Reject orthographic and non-world passes.
   bool applied=false;
   float bias=0, scale=0;
   if(camera.history){
     auto& m=camera.prior.a;
     float a=0;
     for(int i=0;i<3;++i) a+=m[i][2]*m[i][3];
     const float b=m[3][2]-a*m[3][3];
     const float pixel=2.f*std::tan(.5f*camera.fov)/float(h);
     if(a<=.001f && b>0 && pixel>0){
       bias=a;scale=b;
     }
     if(gtao && aoPSO && scale>0){
       struct {unsigned width,height;float a,b,pixel;} projection{w,h,a,b,pixel};
       cmd->SetComputeRootSignature(root.Get());cmd->SetPipelineState(aoPSO.Get());
       cmd->SetComputeRootDescriptorTable(0,heap->GetGPUDescriptorHandleForHeapStart());
       cmd->SetComputeRoot32BitConstants(1,5,&projection,0);
       cmd->Dispatch((w+11)/12,(h+11)/12,1);
       transition(cmd,color.Get(),write,D3D12_RESOURCE_STATE_COPY_SOURCE);
       transition(cmd,scene,read,D3D12_RESOURCE_STATE_COPY_DEST);
       D3D12_TEXTURE_COPY_LOCATION dst{},src{};dst.pResource=scene;src.pResource=color.Get();
       cmd->CopyTextureRegion(&dst,0,0,0,&src,nullptr);
       transition(cmd,scene,D3D12_RESOURCE_STATE_COPY_DEST,read);
       transition(cmd,color.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,write);
       applied=true;
       if(!aoActive) REXGPU_INFO("HP5 GTAO active {}x{} projection {} {} {}",w,h,a,b,pixel);
     }
   }
   reset |= applied!=aoActive;
   aoActive=applied;
   bool useSkin=mode && skin.ready && skin.pipeline && camera.valid && !reset;
   if(useSkin){
     transition(cmd,z,read,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
     transition(cmd,skin.target.Get(),read,D3D12_RESOURCE_STATE_RENDER_TARGET);
     skin.draw(cmd,heap->GetGPUDescriptorHandleForHeapStart(),w,h);
     transition(cmd,skin.target.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,read);
     transition(cmd,z,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,read);
   }
   auto finishWorld=[&]{
     unsigned flags=postFailed ? 0 : effects;
     if(!scale) flags&=~WorldPost::dof;
     if(flags){
       auto d=scene->GetDesc();
       WorldPost::Constants info{w,h,flags,unsigned(reset || !post.hasFocus || !camera.valid),
         bias,scale,1.f-std::exp(-ms*.010f),0.f,
         1.f/float(d.Width),1.f/float(d.Height)};
       transition(cmd,color.Get(),read,write);
       post.render(cmd,transition,info);
       transition(cmd,color.Get(),write,D3D12_RESOURCE_STATE_COPY_SOURCE);
       transition(cmd,scene,read,D3D12_RESOURCE_STATE_COPY_DEST);
       D3D12_TEXTURE_COPY_LOCATION dst{},src{};
       dst.pResource=scene;src.pResource=color.Get();
       cmd->CopyTextureRegion(&dst,0,0,0,&src,nullptr);
       transition(cmd,scene,D3D12_RESOURCE_STATE_COPY_DEST,read);
       transition(cmd,color.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,read);
     } else post.hasFocus=false;
     transition(cmd,z,read,D3D12_RESOURCE_STATE_DEPTH_WRITE);
     transition(cmd,scene,read,D3D12_RESOURCE_STATE_RENDER_TARGET);
   };
   if(!mode){
     transition(cmd,color.Get(),write,read);
     finishWorld();
     last=0;used=true;px=py=0;
     return;
   }
   for(auto* r:{depth.Get(),velocity.Get(),mask.Get(),out.Get()}) transition(cmd,r,read,write);
   cmd->SetComputeRootSignature(root.Get());cmd->SetPipelineState(flow.Get());
   cmd->SetComputeRootDescriptorTable(0,heap->GetGPUDescriptorHandleForHeapStart());
   struct {unsigned width,height,clear,valid;float dx,dy,jx,jy;Camera::Matrix transform;}
     data{w,h,unsigned(reset),unsigned(camera.valid)+2u*unsigned(useSkin),x-px,y-py,x,y,camera.transform};
   static_assert(sizeof(data)==96);
   cmd->SetComputeRoot32BitConstants(1,24,&data,0);
   cmd->Dispatch(w/8,h/8,1);
   for(auto* r:{color.Get(),depth.Get(),velocity.Get(),mask.Get()}) transition(cmd,r,write,read);
   bool ok=evaluate(cmd,reset,reset?16.67f:ms);
   transition(cmd,out.Get(),write,read);
   if(ok){
     transition(cmd,previous.Get(),read,D3D12_RESOURCE_STATE_COPY_DEST);
     transition(cmd,color.Get(),read,D3D12_RESOURCE_STATE_COPY_SOURCE);
     cmd->CopyResource(previous.Get(),color.Get());
     transition(cmd,previous.Get(),D3D12_RESOURCE_STATE_COPY_DEST,read);
     transition(cmd,color.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,read);
     // Preserve the unfiltered input for motion estimation. Reuse its
     // storage only after the history copy and both vendor dispatches.
     Resource* finalImage=out.Get();
     constexpr unsigned amount=40;
     if(sharpPSO){
       transition(cmd,color.Get(),read,write);
       cmd->SetDescriptorHeaps(1,&descriptors);
       cmd->SetComputeRootSignature(sharpRoot.Get());
       cmd->SetPipelineState(sharpPSO.Get());
       auto table=heap->GetGPUDescriptorHandleForHeapStart();
       table.ptr+=8*dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
       cmd->SetComputeRootDescriptorTable(0,table);
       const unsigned args[]={w,h,amount};
       cmd->SetComputeRoot32BitConstants(1,3,args,0);
       cmd->Dispatch((w+7)/8,(h+7)/8,1);
       transition(cmd,color.Get(),write,read);
       finalImage=color.Get();
     }
     transition(cmd,scene,read,D3D12_RESOURCE_STATE_COPY_DEST);
     transition(cmd,finalImage,read,D3D12_RESOURCE_STATE_COPY_SOURCE);
     D3D12_TEXTURE_COPY_LOCATION dst{},src{};dst.pResource=scene;src.pResource=finalImage;
     cmd->CopyTextureRegion(&dst,0,0,0,&src,nullptr);
     transition(cmd,scene,D3D12_RESOURCE_STATE_COPY_DEST,read);
     transition(cmd,finalImage,D3D12_RESOURCE_STATE_COPY_SOURCE,read);
     if(last!=mode) REXGPU_INFO("HP5 native AA active {} {}x{} sharpness {}%",mode==1?"FSR 3.1 Native AA":"DLAA",w,h,amount);
     last=mode;used=true;px=x;py=y;
   } else {
     REXGPU_ERROR("HP5 native AA failed {}",mode);caps.fetch_and(~mode);mode=0;
   }
   finishWorld();
 }
 void swap(std::string_view choice){
   if(!used){ last=0;camera.history=false; }
   parchment=false;
   skin.begin(used);
   camera.begin();
   gtao=wantGTAO.load();
   sawGlow=false;
   effects=wantPost.load();
   if(!dialogueCamera.load(std::memory_order_relaxed)) effects&=~WorldPost::dof;
   if(!(effects&WorldPost::dof)) post.hasFocus=false;
   mode=(choice=="fsr_native"?1u:choice=="dlaa"?2u:0u)&caps.load();
   used=false;draws=0;jitter=false;
   constexpr float hx[]={0,-.25f,.25f,-.375f,.125f,-.125f,.375f,-.4375f};
   constexpr float hy[]={-.16667f,.16667f,-.38889f,-.05556f,.27778f,-.27778f,.05556f,.38889f};
   x=mode?hx[phase]:0;y=mode?hy[phase]:0;phase=(phase+1)%8;
 }
};
static Pipeline aa;
}
