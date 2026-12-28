#include "common.h"
#include "install.h"
void report(int percent,Str msg){std::cout<<percent<<"%"<<std::endl;}
int wmain(int argc,wchar_t**argv)try{
    check(argc==3);
    root=fs::absolute(argv[1]);
    install(fs::absolute(argv[2]));
    return 0;
}catch(std::exception& e){std::cerr<<e.what();return 1;}
catch(Str e){std::wcerr<<e;return 1;}
