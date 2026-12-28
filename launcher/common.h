#pragma once
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <bcrypt.h>
#include <compressapi.h>
#include <filesystem>
#include <fstream>
#include <array>
#include <vector>
#include <iostream>
#include <string>
#include <algorithm>
#include <cstdint>
#include <stdexcept>
#pragma comment(lib,"bcrypt.lib")
#pragma comment(lib,"cabinet.lib")
namespace fs=std::filesystem;
using Path=fs::path;
using namespace std::string_literals;
using Bytes=std::vector<unsigned char>;
using u64=uint64_t;
using u32=uint32_t;
using Str=std::wstring;
constexpr const char* names[]={"default.xex","data.big","data2.big","data3.big","movies.big","movies2.big","music.big"};
constexpr const char* languages[]={"","ru","text-ru-voice-en","text-en-voice-ru"};
constexpr size_t chunk=2<<20;
void check(bool good,const char* why="File format or I/O error"){if(!good) throw std::runtime_error(why);}
void readBytes(std::istream& s,void* p,size_t n){check(bool(s.read((char*)p,n)));}
void writeBytes(std::ostream& s,const void* p,size_t n){check(bool(s.write((const char*)p,n)),"Write failed. Check free disk space.");}
template<class T> void put(std::ostream& s,T val){writeBytes(s,&val,sizeof val);}
template<class T> T get(std::istream& s){T val;readBytes(s,&val,sizeof val);return val;}
struct Digest{
    BCRYPT_ALG_HANDLE alg{};
    BCRYPT_HASH_HANDLE hash{};
    Digest(){
        check(!BCryptOpenAlgorithmProvider(&alg,BCRYPT_SHA256_ALGORITHM,nullptr,0));
        check(!BCryptCreateHash(alg,&hash,nullptr,0,nullptr,0,0));
    }
    void add(unsigned char* p,size_t n){check(!BCryptHashData(hash,p,(ULONG)n,0));}
    std::string finish(){
        unsigned char bytes[32];check(!BCryptFinishHash(hash,bytes,32,0));
        std::string r;for(auto v:bytes){r+="0123456789abcdef"[v>>4];r+="0123456789abcdef"[v&15];}return r;
    }
    ~Digest(){BCryptDestroyHash(hash);BCryptCloseAlgorithmProvider(alg,0);}
};
std::string checksum(const Path& file){
    std::ifstream in(file,std::ios::binary);
    Digest d;Bytes b(chunk);
    for(auto n=fs::file_size(file);n;){size_t k=std::min<u64>(chunk,n);readBytes(in,b.data(),k);d.add(b.data(),k);n-=k;}
    return d.finish();
}
void transfer(std::istream& in,std::ostream& out,u64 n){
    Bytes b(chunk);
    while(n){size_t k=std::min<u64>(chunk,n);readBytes(in,b.data(),k);writeBytes(out,b.data(),k);n-=k;}
}
