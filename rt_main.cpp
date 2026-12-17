#define NOMINMAX
#include <windows.h>
#include <intrin.h>
#include <iostream>
#include <string>

int rt_run(int argc,char** argv);

int main(int argc,char** argv) try {
    int cpu[4];
    __cpuid(cpu,1);
    constexpr int need=(1<<12)|(1<<27)|(1<<28);
    if((cpu[2]&need)!=need || (_xgetbv(0)&6)!=6) throw std::runtime_error("FMA and OS YMM support required");
    __cpuidex(cpu,7,0);
    if(!(cpu[1]&32)) throw std::runtime_error("AVX2 required");
    return rt_run(argc,argv);
} catch(const std::exception& e) {
    std::cerr<<"ZERO RT: "<<e.what()<<"\n";
    return 1;
}
