#include <acl/decompression/decompress.h>
#include <cstdio>
#include <vector>
#include <cstdlib>
#include <cstring>
using namespace acl;
struct W: track_writer{ float*o; 
 void RTM_SIMD_CALL write_rotation(uint32_t t, rtm::quatf_arg0 r){rtm::quat_store(r,o+t*10);}
 void RTM_SIMD_CALL write_translation(uint32_t t, rtm::vector4f_arg0 r){rtm::vector_store3(r,o+t*10+4);}
 void RTM_SIMD_CALL write_scale(uint32_t t, rtm::vector4f_arg0 r){rtm::vector_store3(r,o+t*10+7);}
};
struct S: default_transform_decompression_settings{ };
int main(int c,char**v){FILE*f=fopen(v[1],"rb");fseek(f,0,2);long n=ftell(f);rewind(f);std::vector<char>d(n);fread(d.data(),1,n,f);fclose(f);
 long p=-1;for(long i=8;i<n-4;i++)if(!memcmp(&d[i],"\x11\xac\x11\xac",4)){p=i-8;break;}
 uint32_t sz;memcpy(&sz,&d[p],4);void*m=_aligned_malloc(sz+64,64);memcpy(m,&d[p],sz);
 const char*err=0;auto t=make_compressed_tracks(m);error_result er; t=make_compressed_tracks(m,&er);if(!t){printf("ERR %s\n",er.c_str());return 1;}
 int N=t->get_num_tracks(),K=t->get_num_samples_per_track();float dur=t->get_duration();
 decompression_context<S> ctx;if(!ctx.initialize(*t)){puts("init");return 1;}
 int out=atoi(v[3]);std::vector<float>b(N*10);FILE*g=fopen(v[2],"wb");fwrite(&N,4,1,g);fwrite(&out,4,1,g);fwrite(&dur,4,1,g);
 for(int i=0;i<out;i++){ctx.seek(out>1?dur*i/(out-1):0,sample_rounding_policy::none);W w;w.o=b.data();ctx.decompress_tracks(w);fwrite(b.data(),4,N*10,g);}
 fclose(g);printf("%s N%d K%d rate %g dur %g default_scale %d\n",v[2],N,K,t->get_sample_rate(),dur,t->get_default_scale());}
