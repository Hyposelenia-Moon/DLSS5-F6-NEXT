// SPDX-License-Identifier: GPL-3.0-or-later
// Genuine DXBC and native D3D11 execution. Only the game-side CRC tags
// are fixtures. No game, monitor or private reference frames are involved.
#define F6_RENO_TEST
#define NOMINMAX
#include "../RenoNative.cpp"
#include <d3dcompiler.h>
#include <dxgi1_4.h>
#include <algorithm>
#include <cstdio>
#include <stdexcept>
#include <sstream>
#include <map>
#pragma comment(lib,"d3d11.lib")
#pragma comment(lib,"d3dcompiler.lib")
#pragma comment(lib,"dxgi.lib")

using namespace f6hdr;
using namespace f6hdr::native;
#define CHECK(x) do { if (!(x)) throw std::runtime_error(#x); } while (false)
#define HR(x) do { const HRESULT result_=(x); if(FAILED(result_)) { std::printf("HRESULT %08X ",unsigned(result_)); throw std::runtime_error(#x); } } while (false)

ComPtr<ID3DBlob> Compile(const char* code,const char* target)
{
    ComPtr<ID3DBlob> blob,errors;
    const auto hr=D3DCompile(code,strlen(code),nullptr,nullptr,nullptr,"main",target,
                             D3DCOMPILE_ENABLE_STRICTNESS,0,&blob,&errors);
    if(errors) std::puts(static_cast<const char*>(errors->GetBufferPointer()));
    HR(hr);
    return blob;
}

void Fixture(ID3D11DeviceChild* shader, uint32_t crc, bool compute)
{
    Tag tag {Identify(crc,compute),crc};
    CHECK(tag.slot!=Slot::Unknown);
    HR(shader->SetPrivateData(TagKey,sizeof(tag),&tag));
}

using Pixel=std::array<float,4>;
using Lut=std::vector<uint32_t>;

int main(int argc, char** argv) try
{
    const bool matrix=argc>1 && std::string_view(argv[argc-1])=="--matrix";
    if(matrix) --argc;
    ComPtr<IDXGIFactory4> factory;
    HR(CreateDXGIFactory1(IID_PPV_ARGS(&factory)));
    ComPtr<IDXGIAdapter1> adapter;
    if(argc==2 && std::string_view(argv[1])=="--warp") {
        HR(factory->EnumWarpAdapter(IID_PPV_ARGS(&adapter)));
    } else {
        CHECK(argc==3 && std::string_view(argv[1])=="--adapter");
        UINT index=0;
        const std::string_view arg=argv[2];
        auto parsed=std::from_chars(arg.data(),arg.data()+arg.size(),index);
        CHECK(parsed.ec==std::errc{} && parsed.ptr==arg.data()+arg.size());
        HR(factory->EnumAdapters1(index,&adapter));
    }
    DXGI_ADAPTER_DESC1 info {};
    HR(adapter->GetDesc1(&info));
    std::printf("D3D11 %ls | synthetic game tags + original DXBC\n",info.Description);
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    HR(D3D11CreateDevice(adapter.Get(),D3D_DRIVER_TYPE_UNKNOWN,nullptr,0,nullptr,0,
                         D3D11_SDK_VERSION,&dev,nullptr,&ctx));
    auto* d=dev.Get();
    auto* c=ctx.Get();
    std::vector<unsigned char> data;
    const char* error = nullptr;
    CHECK(ReadResource("F6-HDR/reference.bin",data,error) && !error);
    data.back()^=1;
    const fs::path bad="bad-shader-resource.tmp";
    CHECK(!fs::exists(bad));
    CHECK(std::ofstream(bad,std::ios::binary).write(reinterpret_cast<char*>(data.data()),data.size()));
    CHECK(!ReadResource(bad,data,error) && std::string_view(error)=="reference SHA-256 mismatch");
    CHECK(std::ofstream(bad,std::ios::binary).write("X",1));
    CHECK(!ReadResource(bad,data,error) && std::string_view(error)=="unexpected reference size");
    fs::remove(bad);
    CHECK(!ReadResource(bad,data,error) && std::string_view(error)=="cannot open F6-HDR/reference.bin");
    CHECK(!FrameTrace::Limit("-1") && !FrameTrace::Limit("1X") && !FrameTrace::Limit("601"));
    CHECK(FrameTrace::Limit("600")==600 && FrameTrace::Limit("1")==1);
    FrameTrace trace;
    trace.Record(Event::Ui);
    CHECK(trace.Finish().empty());
    trace.remaining=2;
    CHECK(trace.Finish()=="EMPTY");
    for (int n=0;n<129;++n) trace.Record(Event::Sr);
    CHECK(trace.Finish().ends_with(",TRUNCATED") && trace.Finish().empty());
    CHECK(ShaderCrc(Bytes(reinterpret_cast<const unsigned char*>("123456789"),9))==0xcbf43926u);
    CHECK(Identify(0x458BA966,false)==Slot::Unknown && Identify(0xF6765135,true)==Slot::Unknown);
    Runtime().Load(fs::current_path());
    CHECK(Runtime().Snapshot().valid && Runtime().Snapshot().filePresent);
    const auto saved = fs::current_path();
    fs::create_directory("missing-data");
    fs::current_path("missing-data");
    CHECK(!Publish(d,true,false));
    fs::current_path(saved);
    CHECK(!Publish(d,true,false)); // failed item cached until toggle
    CHECK(!Publish(d,false,false) && Publish(d,true,false));
    const auto p=StateForDevice().device.load();
    CHECK(p && p->ready);
    const auto defaults=Runtime().Snapshot().settings;
    auto options=defaults;
    const auto apply=[&] { Runtime().UpdateSettings(options); CHECK(Publish(d,true,false)); };
    const auto base=Encode(defaults,false);
    CHECK(base[0]==1000 && base[1]==500 && base[2]==400 && base[3]==3 &&
          std::abs(base[9]-1.015f)<.0001f && base[19]==1 && base[22]==.5f &&
          base[23]==1 && base[25]==1 && base[26]==600 && base[27]==0);
    CHECK(std::abs(HighlightGain(60)-1.03f)<.0001f && std::abs(HighlightGain(100)-1.2f)<.0001f);

    Pixel coefficients[33] {};
    coefficients[2]={203,1.f/203,0,1};
    coefficients[3]={1.f/32,1.f/32,0,0};
    coefficients[4]={1,2,3,4};
    coefficients[5]={1,0,0,0};
    coefficients[6][0]=coefficients[7][1]=coefficients[8][2]=1;
    coefficients[30]={.25f,.25f,.25f,.25f};
    D3D11_BUFFER_DESC bd {};
    bd.ByteWidth=sizeof(coefficients);
    bd.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
    D3D11_SUBRESOURCE_DATA init {coefficients};
    ComPtr<ID3D11Buffer> b0,old;
    HR(d->CreateBuffer(&bd,&init,&b0));
    bd.ByteWidth=1024;
    HR(d->CreateBuffer(&bd,nullptr,&old));
    c->CSSetConstantBuffers(0,1,b0.GetAddressOf());
    c->PSSetConstantBuffers(0,1,b0.GetAddressOf());
    const UINT first=16,count=32;
    if(p->ranged) {
        p->ranged->CSSetConstantBuffers1(Register,1,old.GetAddressOf(),&first,&count);
        p->ranged->PSSetConstantBuffers1(Register,1,old.GetAddressOf(),&first,&count);
    } else {
        c->CSSetConstantBuffers(Register,1,old.GetAddressOf());
        c->PSSetConstantBuffers(Register,1,old.GetAddressOf());
    }
    const auto restored=[&](bool compute) {
        UINT offset=0,n=0;
        ComPtr<ID3D11Buffer> got;
        if(p->ranged) {
            if(compute) p->ranged->CSGetConstantBuffers1(Register,1,&got,&offset,&n);
            else p->ranged->PSGetConstantBuffers1(Register,1,&got,&offset,&n);
            CHECK(offset==first && n==count);
        } else if(compute) c->CSGetConstantBuffers(Register,1,&got);
        else c->PSGetConstantBuffers(Register,1,&got);
        CHECK(got==old);
    };
    D3D11_SAMPLER_DESC sd {};
    sd.Filter=D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU=sd.AddressV=sd.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.ComparisonFunc=D3D11_COMPARISON_ALWAYS;
    sd.MaxLOD=1;
    ComPtr<ID3D11SamplerState> sampler;
    HR(d->CreateSamplerState(&sd,&sampler));
    ID3D11SamplerState* samplers[]={sampler.Get(),sampler.Get(),sampler.Get()};
    c->CSSetSamplers(0,1,samplers);
    c->PSSetSamplers(0,3,samplers);
    D3D11_TEXTURE2D_DESC td {256,4,1,1,DXGI_FORMAT_R32G32B32A32_FLOAT,{1,0},D3D11_USAGE_DEFAULT,D3D11_BIND_SHADER_RESOURCE};
    std::vector<Pixel> pixels(td.Width*td.Height,{.5f,.25f,.125f,.5f});
    const auto texture=[&] {
        ComPtr<ID3D11Texture2D> tex;
        ComPtr<ID3D11ShaderResourceView> srv;
        D3D11_SUBRESOURCE_DATA src {pixels.data(),td.Width*UINT(sizeof(Pixel))};
        HR(d->CreateTexture2D(&td,&src,&tex));
        HR(d->CreateShaderResourceView(tex.Get(),nullptr,&srv));
        return srv;
    };
    auto sample=texture();
    for(UINT i=0;i<pixels.size();++i) pixels[i].fill(float(i%td.Width)/255.f);
    auto curve=texture();
    ID3D11ShaderResourceView* views[]={sample.Get(),sample.Get(),curve.Get()};
    c->CSSetShaderResources(0,2,views);
    c->PSSetShaderResources(0,3,views);

    D3D11_TEXTURE3D_DESC volume {32,32,32,1,DXGI_FORMAT_R10G10B10A2_UNORM,D3D11_USAGE_DEFAULT,D3D11_BIND_UNORDERED_ACCESS};
    ComPtr<ID3D11Texture3D> lut,readLut;
    ComPtr<ID3D11UnorderedAccessView> uav;
    HR(d->CreateTexture3D(&volume,nullptr,&lut));
    HR(d->CreateUnorderedAccessView(lut.Get(),nullptr,&uav));
    volume.Usage=D3D11_USAGE_STAGING;
    volume.BindFlags=0;
    volume.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    HR(d->CreateTexture3D(&volume,nullptr,&readLut));
    c->CSSetUnorderedAccessViews(0,1,uav.GetAddressOf(),nullptr);
    const auto csCode=Compile("RWTexture3D<float4> dest:register(u0); [numthreads(4,4,4)] void main(uint3 id:SV_DispatchThreadID){dest[id]=0;}","cs_5_0");
    ComPtr<ID3D11ComputeShader> cs;
    HR(d->CreateComputeShader(csCode->GetBufferPointer(),csCode->GetBufferSize(),nullptr,&cs));
    Remember(cs.Get(),csCode->GetBufferPointer(),csCode->GetBufferSize(),true);
    c->CSSetShader(cs.Get(),nullptr,0);
    const auto currentCS=[&] {
        ComPtr<ID3D11ComputeShader> bound;
        c->CSGetShader(&bound,nullptr,nullptr);
        return bound;
    };
    { Scope unrecognized(c,Stage::Compute,true,true); CHECK(currentCS()==cs); }
    CHECK(p->exported.empty());
    options.DumpLUTShaders=1;
    apply();
    { Scope wrongSize(c,Stage::Compute,true,false); }
    CHECK(p->exported.empty());
    { Scope dump(c,Stage::Compute,true,true); CHECK(currentCS()==cs); }
    CHECK(p->exported.size()==1);
    char dumpFile[64];
    std::snprintf(dumpFile,sizeof(dumpFile),"unintegrated_lutbuilder_%08X.cso",*p->exported.begin());
    CHECK(fs::file_size(p->dumps/dumpFile)==csCode->GetBufferSize());
    options=defaults;
    apply();
    const auto dispatch=[&](unsigned index) {
        Fixture(cs.Get(),table[index].gameCrc,true);
        const UINT clear[4]={};
        c->ClearUnorderedAccessViewUint(uav.Get(),clear);
        { Scope scope(c,Stage::Compute,true,true);
          CHECK(currentCS()==p->lut[index]);
          c->Dispatch(8,8,8); }
        CHECK(currentCS()==cs);
        restored(true);
        c->CopyResource(readLut.Get(),lut.Get());
        D3D11_MAPPED_SUBRESOURCE m {};
        HR(c->Map(readLut.Get(),0,D3D11_MAP_READ,0,&m));
        Lut values;
        for(unsigned z=0;z<32;++z) for(unsigned y=0;y<32;++y) {
            auto row=reinterpret_cast<const uint32_t*>(static_cast<char*>(m.pData)+z*m.DepthPitch+y*m.RowPitch);
            for(unsigned x=0;x<32;++x) values.push_back(row[x]&0x3fffffffu);
        }
        c->Unmap(readLut.Get(),0);
        CHECK(values.size()==32768 && *std::max_element(values.begin(),values.end())>0);
        return values;
    };
    const auto difference=[](const Lut& a,const Lut& b) {
        size_t n=0;
        for(size_t i=0;i<a.size();++i) if(a[i]!=b[i]) ++n;
        return n;
    };
    for(unsigned index=0;index<3;++index) {
        options=defaults; apply();
        auto native=dispatch(index);
        options.ToneMapScaling=1; apply();
        auto scale=difference(native,dispatch(index));
        options=defaults; options.ColorGradeExposure=.65f; apply();
        auto exposure=difference(native,dispatch(index));
        options=defaults; options.ToneMapType=2; apply();
        auto filmic=dispatch(index);
        options.SDRFilmicColorGradeExposure=1.5f; apply();
        auto bank=difference(filmic,dispatch(index));
        options.ToneMapType=0; apply();
        auto vanilla=difference(native,dispatch(index));
        std::printf("LUT %08X changed RGB voxels /32768: PsychoV=%zu exposure=%zu Filmic=%zu FilmicExposure=%zu Vanilla=%zu\n",
            table[index].gameCrc,scale,exposure,difference(native,filmic),bank,vanilla);
        CHECK(scale && exposure && difference(native,filmic) && bank && vanilla);
    }

    options=defaults; apply();
    const auto vsCode=Compile(R"(
        struct Out {float4 pos:SV_Position;float2 a:TEXCOORD0;float2 b:TEXCOORD1;float2 c:TEXCOORD2;float2 d:TEXCOORD3;};
        Out main(uint i:SV_VertexID) {
            Out o; o.pos=float4(i==1?3:-1,i==2?-3:1,0,1);
            o.a=o.b=o.c=o.d=float2(.5,.5);return o;
        })","vs_5_0");
    const auto psCode=Compile("float4 main():SV_Target{return 0;}","ps_5_0");
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps;
    HR(d->CreateVertexShader(vsCode->GetBufferPointer(),vsCode->GetBufferSize(),nullptr,&vs));
    HR(d->CreatePixelShader(psCode->GetBufferPointer(),psCode->GetBufferSize(),nullptr,&ps));
    c->VSSetShader(vs.Get(),nullptr,0);
    c->PSSetShader(ps.Get(),nullptr,0);
    c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    D3D11_VIEWPORT viewport {0,0,1,1,0,1};
    c->RSSetViewports(1,&viewport);
    td.Width=td.Height=1;
    td.BindFlags=D3D11_BIND_RENDER_TARGET;
    ComPtr<ID3D11Texture2D> color,readColor;
    ComPtr<ID3D11RenderTargetView> rtv;
    HR(d->CreateTexture2D(&td,nullptr,&color));
    HR(d->CreateRenderTargetView(color.Get(),nullptr,&rtv));
    c->OMSetRenderTargets(1,rtv.GetAddressOf(),nullptr);
    td.BindFlags=0; td.Usage=D3D11_USAGE_STAGING; td.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    HR(d->CreateTexture2D(&td,nullptr,&readColor));
    const auto currentPS=[&] {
        ComPtr<ID3D11PixelShader> bound;
        c->PSGetShader(&bound,nullptr,nullptr);
        return bound;
    };
    const auto draw=[&](uint32_t crc) {
        Fixture(ps.Get(),crc,false);
        const auto slot=Identify(crc,false);
        { Scope scope(c,Stage::Raster,true);
          CHECK(currentPS()==(slot==Slot::Video?p->video:slot==Slot::Bloom?p->bloom:ps));
          c->Draw(3,0); }
        CHECK(currentPS()==ps);
        restored(false);
        c->CopyResource(readColor.Get(),color.Get());
        D3D11_MAPPED_SUBRESOURCE m {};
        HR(c->Map(readColor.Get(),0,D3D11_MAP_READ,0,&m));
        Pixel result;
        std::memcpy(result.data(),m.pData,sizeof(result));
        c->Unmap(readColor.Get(),0);
        return result;
    };
    const auto bloom=draw(0xF6765135);
    CHECK(std::abs(bloom[0]-.25f)<1e-5f && std::abs(bloom[3]-.5f)<1e-5f);
    options.BloomStrengthV2=0; apply();
    CHECK(draw(0xF6765135)[0]==0);
    options=defaults; apply();
    std::array<Pixel,33> scene;
    std::copy_n(coefficients,33,scene.begin());
    // The composition PS uses b0 for the four-row display lookup, while
    // the LUT CS above uses these same registers for its colour matrix.
    coefficients[4]={1000,2000,4000,10000};
    coefficients[5].fill(1.f/1000);
    coefficients[6].fill(0);
    c->UpdateSubresource(b0.Get(),0,nullptr,coefficients,0,0);
    const auto ui=draw(0xAE711F61);
    options.ToneMapUINits=200; apply();
    const auto dim=draw(0xAE711F61);
    options=defaults; apply();
    draw(0x9836ACA7);
    CHECK(Publish(d,true,false,false) && p->seenVideo);
    auto video=draw(0xAE711F61);
    apply();
    CHECK(!p->seenVideo && draw(0xAE711F61)==ui);
    options.ToneMapVideoNits=2000; apply();
    draw(0x6D04DCD8);
    const auto peak=draw(0xAE711F61);
    std::printf("PS synthetic R: bloom=%.6f UI400=%.6f UI200=%.6f video600=%.6f video2000=%.6f\n",
                bloom[0],ui[0],dim[0],video[0],peak[0]);
    CHECK(ui[0]>dim[0] && video!=ui && peak!=video);
    options.VideoAutoHDR=0; apply();
    draw(0x6D04DCD8);
    CHECK(!p->seenVideo && draw(0xAE711F61)==ui);
    CHECK(Publish(d,true,false) && Runtime().Snapshot().nativeMask==16);
    draw(0xF6765135);
    for(unsigned i=0;i<3;++i) dispatch(i);
    CHECK(Publish(d,true,false) && Runtime().Snapshot().nativeMask==31);
    options=defaults; apply();
    CHECK(Runtime().Snapshot().nativeMask==0);
    if(matrix) {
        // Measure parameter sensitivity against the default of the same
        // field and mode. This is not an image-fidelity comparison.
        struct Probe { Lut lut[3]; Pixel glow,ui,video; Constants constants; };
        std::map<std::string,Probe> controls;
        std::ifstream input("cases.txt");
        CHECK(input);
        size_t submitted=0;
        for(std::string line;std::getline(input,line);) {
            std::istringstream row(line);
            std::string name,assignment;
            CHECK(row>>name);
            options=defaults;
            while(row>>assignment) {
                auto sep=assignment.find('=');
                CHECK(sep!=std::string::npos);
                auto field=std::find_if(std::begin(RenoFields),std::end(RenoFields),
                    [&](const RenoField& f){return assignment.substr(0,sep)==f.name;});
                CHECK(field!=std::end(RenoFields) && field->Parse(assignment.substr(sep+1),options));
            }
            apply();
            Probe measured;
            measured.constants=Encode(options,false);
            c->UpdateSubresource(b0.Get(),0,nullptr,scene.data(),0,0);
            for(unsigned i=0;i<3;++i) measured.lut[i]=dispatch(i);
            c->UpdateSubresource(b0.Get(),0,nullptr,coefficients,0,0);
            measured.glow=draw(0xF6765135);
            measured.ui=draw(0xAE711F61);
            draw(0x9836ACA7);
            measured.video=draw(0xAE711F61);
            CHECK(Publish(d,true,false) && Runtime().Snapshot().nativeMask==31);
            ++submitted;
            const auto group=name.substr(0,name.rfind('_'));
            if(name.ends_with("_default") || name=="baseline_highlights")
                controls.emplace(group,measured);
            const auto& ref=controls.at(group=="mix" ? "baseline" : group);
            const auto constants=ref.constants!=measured.constants;
            const auto a=difference(ref.lut[0],measured.lut[0]);
            const auto b=difference(ref.lut[1],measured.lut[1]);
            const auto f=difference(ref.lut[2],measured.lut[2]);
            const auto glow=ref.glow!=measured.glow, menu=ref.ui!=measured.ui, movie=ref.video!=measured.video;
            std::printf("probe %s b13=%d LUT=%zu/%zu/%zu bloom=%d UI=%d video=%d\n",
                        name.c_str(),constants,a,b,f,glow,menu,movie);
            if(group=="mix") CHECK(constants && (a || b || f || glow || menu || movie));
            else if(name.find("_alternate")!=std::string::npos &&
                    group!="SettingsMode" && group!="uiLanguage" && group!="DumpLUTShaders")
                CHECK(constants && (a || b || f || glow || menu || movie));
        }
        CHECK(submitted==150);
        std::puts("PASS 150 synthetic probes with all five shader submissions each");
    }
    options=defaults;
    apply();
    p->trace.remaining=3;
    draw(0xF6765135);
    for (unsigned i=0;i<3;++i) dispatch(i);
    TraceSr(nullptr, Event::SrFailed);
    TraceSr(c,Event::BeforeSr);
    TraceSr(c,Event::Sr);
    TraceSr(c,Event::SrOk);
    draw(0xAE711F61);
    draw(0x9836ACA7);
    draw(0xAE711F61);
    CHECK(p->trace.Finish()=="Bloom,LUT2,LUT1,LUT0,BeforeSR,SR,SR_OK,UI,MarkerA,Video");
    draw(0x6D04DCD8);
    CHECK(Publish(d,true,false) && !p->seenVideo);
    draw(0xAE711F61);
    CHECK(p->trace.Finish()=="UI");
    ObserveExecutableName(AddonName);
    CHECK(AddonConflict());
    { Scope blocked(c,Stage::Raster,true); CHECK(currentPS()==ps); }
    CHECK(!Publish(d,true,false) && !Runtime().Snapshot().nativeReady);
    externalAddonLoaded.store(false);
    CHECK(Publish(d,true,false) && !p->seenVideo && draw(0xAE711F61)==ui);
    CHECK(Runtime().SyncNr(true) && !Publish(d,true,true));
    { Scope off(c,Stage::Compute,true,true); CHECK(currentCS()==cs); }
    CHECK(Runtime().SyncNr(false) && Publish(d,true,false));
    CHECK(Runtime().SetEnabled(false) && !Publish(d,true,false));
    { Scope off(c,Stage::Raster,true); CHECK(currentPS()==ps); }
    CHECK(Runtime().SetEnabled(true) && Publish(d,true,false));
    Detach(d);
    CHECK(!Scope::active.load() && !Runtime().Snapshot().nativeReady);
    HR(d->GetDeviceRemovedReason());
    std::puts("PASS 5 shader programs, b13 restoration, marker reset, dump gate, resource retry, CPU trace and addon exclusion");
    return 0;
}
catch(const std::exception& error) {
    std::fprintf(stderr,"FAIL %s\n",error.what());
    return 1;
}
