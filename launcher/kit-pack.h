#pragma once
// Local build utility. Archive paths are relative to the curated kit only.
void kit(const Path& folder,const Path& file){
    COMPRESSOR_HANDLE enc;
    check(CreateCompressor(COMPRESS_ALGORITHM_XPRESS_HUFF,nullptr,&enc));
    std::ofstream out(file,std::ios::binary);
    writeBytes(out,"HP5K01",6);
    Bytes buf(chunk),compressed(2*chunk);
    std::vector<Path> paths;
    for(auto& e:fs::recursive_directory_iterator(folder))if(e.is_regular_file())paths.push_back(e.path());
    std::sort(paths.begin(),paths.end());
    for(auto& p:paths){
        auto rel=p.lexically_relative(folder).generic_u8string();
        check(rel.size()<1024);put(out,u32(rel.size()));writeBytes(out,rel.data(),rel.size());
        u64 size=fs::file_size(p);put(out,size);
        std::ifstream in(p,std::ios::binary);
        while(size){
            size_t n=std::min<u64>(chunk,size),bytes=0;readBytes(in,buf.data(),n);
            bool ok=n>=256&&Compress(enc,buf.data(),n,compressed.data(),compressed.size(),&bytes)&&bytes<n;
            put(out,u32(ok?bytes:n));writeBytes(out,ok?compressed.data():buf.data(),ok?bytes:n);
            size-=n;
        }
    }
    put(out,0u);CloseCompressor(enc);
    out.close();check(bool(out));
}
