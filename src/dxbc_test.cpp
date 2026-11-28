#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <cstdio>
#include <string>
#include <vector>
#include "dxbc_patch.h"
#pragma comment(lib,"d3d11.lib")
#pragma comment(lib,"d3dcompiler.lib")
static std::vector<uint8_t> rd(const std::wstring &p){ std::vector<uint8_t> v; FILE*f=_wfopen(p.c_str(),L"rb"); if(!f) return v; fseek(f,0,SEEK_END); long n=ftell(f); fseek(f,0,SEEK_SET); v.resize(n); fread(v.data(),1,n,f); fclose(f); return v; }
int wmain(int argc, wchar_t **argv){
	ID3D11Device *dev=nullptr; D3D_FEATURE_LEVEL fl=D3D_FEATURE_LEVEL_11_0;
	HRESULT hr=D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,0,&fl,1,D3D11_SDK_VERSION,&dev,nullptr,nullptr);
	printf("device %08x\n",(unsigned)hr);
	std::wstring dir=argv[1]; dir+=L"\\";
	WIN32_FIND_DATAW fd; HANDLE h=FindFirstFileW((dir+L"*.cso").c_str(),&fd);
	int nvs=0,nps=0,sk=0,vsok=0,vsbad=0,psok=0,psbad=0,hashok=0,hashbad=0; std::vector<int> loads(8,0); bool dumped=false,dumpps=false;
	do{
		auto code=rd(dir+fd.cFileName);
		if(code.size()<32) continue;
		uint32_t cs[4]; dxbc::checksum(code.data(),(uint32_t)code.size(),cs);
		if(memcmp(cs,code.data()+4,16)==0) ++hashok; else ++hashbad;
		dxbc::Container c; if(!dxbc::parse(code.data(),code.size(),c)) continue;
		auto*sh=dxbc::find(c,dxbc::fourcc("SHEX")); if(!sh) continue;
		uint32_t ty=(((uint32_t*)sh->data.data())[0]>>16)&0xffff;
		if(ty==1){ ++nvs;
			if(dxbc::is_skinned_vs(code.data(),code.size())){ ++sk;
				std::vector<uint8_t> o; uint32_t reg=0,l=0;
				if(dxbc::patch_vs(code.data(),code.size(),o,reg,&l)){
					if(l<8) loads[l]++;
					ID3D11VertexShader*vs=nullptr; hr=dev->CreateVertexShader(o.data(),o.size(),nullptr,&vs);
					if(SUCCEEDED(hr)){ ++vsok; vs->Release(); } else { ++vsbad; wprintf(L"VS create fail %s %08x\n",fd.cFileName,(unsigned)hr); }
					if(!dumped&&argc>2){ dumped=true; ID3DBlob*b=nullptr; hr=D3DDisassemble(o.data(),o.size(),0,nullptr,&b); printf("disasm %08x reg %u\n",(unsigned)hr,reg); if(b){ FILE*f=_wfopen(argv[2],L"wb"); fwrite(b->GetBufferPointer(),1,b->GetBufferSize(),f); fclose(f); b->Release(); } }
				} else { wprintf(L"VS patch fail %s\n",fd.cFileName); ++vsbad; }
			}
		} else if(ty==0){ ++nps;
			std::vector<uint8_t> o;
			if(dxbc::patch_ps(code.data(),code.size(),16,o)){
				ID3D11PixelShader*ps=nullptr; hr=dev->CreatePixelShader(o.data(),o.size(),nullptr,&ps);
				if(SUCCEEDED(hr)){ ++psok; ps->Release(); } else { ++psbad; if(psbad<6) wprintf(L"PS create fail %s %08x\n",fd.cFileName,(unsigned)hr); }
				if(!dumpps&&argc>3&&SUCCEEDED(hr)){ dumpps=true; ID3DBlob*b=nullptr; hr=D3DDisassemble(o.data(),o.size(),0,nullptr,&b); if(b){ FILE*f=_wfopen(argv[3],L"wb"); fwrite(b->GetBufferPointer(),1,b->GetBufferSize(),f); fclose(f); b->Release(); } }
			}
		}
	}while(FindNextFileW(h,&fd));
	printf("hash ok %d bad %d | VS %d skinned %d ok %d bad %d | PS %d ok %d bad %d\n",hashok,hashbad,nvs,sk,vsok,vsbad,nps,psok,psbad);
	printf("table loads:"); for(int i=0;i<8;++i) printf(" %d:%d",i,loads[i]); printf("\n");
	return 0;
}
