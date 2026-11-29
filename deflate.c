// Original bounded-work DEFLATE encoder, following RFC 1951. No third-party implementation.
#include <stdint.h>
#define MAX_INPUT 4200000
#define MAX_BLOCK 262144
#define SLOTS 4
static uint8_t input[MAX_INPUT + 272], output[MAX_INPUT * 2 + 4096];
static uint16_t ml[MAX_INPUT][SLOTS], md[MAX_INPUT][SLOTS];
static int32_t head[65536], chain[32768];
static uint32_t dp[MAX_BLOCK + 1], sparse[9][512];
static uint16_t path_len[MAX_BLOCK], path_dist[MAX_BLOCK];
static uint8_t length_symbol[259], distance_symbol[32769];
static const uint16_t lb[29] = {3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258};
static const uint8_t le[29] = {0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0};
static const uint16_t db[30] = {1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577};
static const uint8_t de[30] = {0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13};
static uint32_t out_at, bit_buffer, bit_count;
static void bits(uint32_t v, uint32_t count) {
  bit_buffer |= v << bit_count;
  bit_count += count;
  while (bit_count >= 8) { output[out_at++] = bit_buffer & 255; bit_buffer >>= 8; bit_count -= 8; }
}
static double lg(uint32_t n) {
  if (n < 2) return 0;
  uint32_t e = 31u - (uint32_t)__builtin_clz(n);
  double m = (double)n / (double)(1u << e), z = (m-1)/(m+1), q=z*z;
  return e + 2.8853900817779268*z*(1+q*(1.0/3+q*(1.0/5+q*(1.0/7+q/9))));
}
static uint32_t reverse(uint32_t n, uint32_t count) {
  uint32_t r=0; while(count--) {r=(r<<1)|(n&1);n>>=1;} return r;
}
static void codes(const uint8_t *lengths, uint32_t n, uint16_t *out) {
  uint32_t counts[16]={0}, next[16]={0}, c=0;
  for(uint32_t i=0;i<n;i++) if(lengths[i]) counts[lengths[i]]++;
  for(uint32_t b=1;b<=15;b++){c=(c+counts[b-1])<<1;next[b]=c;}
  for(uint32_t i=0;i<n;i++) out[i]=lengths[i]?(uint16_t)reverse(next[lengths[i]]++,lengths[i]):0;
}
// Build Huffman trees; frequency flattening bounds lengths without risking an invalid tree.
static void tree(const uint32_t *frequency, uint32_t n, uint32_t limit, uint8_t *lengths) {
  uint32_t weight[576]; int16_t parent[576];
  for(uint32_t shift=0;shift<24;shift++) {
    uint32_t active=0, total=n;
    for(uint32_t i=0;i<576;i++) {weight[i]=0;parent[i]=-1;}
    for(uint32_t i=0;i<n;i++) {lengths[i]=0;if(frequency[i]){weight[i]=1+(frequency[i]>>shift);active++;}}
    if(active<2) for(uint32_t i=0;i<n && active<2;i++) if(!weight[i]){weight[i]=1;active++;}
    for(uint32_t step=1;step<active;step++) {
      int32_t a=-1,b=-1;
      for(uint32_t j=0;j<total;j++) if(weight[j] && parent[j]<0){
        if(a<0 || weight[j]<weight[a]){b=a;a=j;} else if(b<0 || weight[j]<weight[b]) b=j;
      }
      weight[total]=weight[a]+weight[b];parent[a]=parent[b]=(int16_t)total;total++;
    }
    uint32_t deepest=0;
    for(uint32_t i=0;i<n;i++) if(weight[i]) {uint32_t d=0;int32_t p=i;while(parent[p]>=0){d++;p=parent[p];}lengths[i]=d;if(d>deepest)deepest=d;}
    if(deepest<=limit) return;
  }
}
static uint32_t match_size(uint32_t a,uint32_t b,uint32_t max) {
  uint32_t k=0;
  while(k+8<=max){uint64_t x,y;__builtin_memcpy(&x,input+a+k,8);__builtin_memcpy(&y,input+b+k,8);if(x!=y)break;k+=8;}
  while(k<max && input[a+k]==input[b+k])k++;
  return k;
}
static void matches(uint32_t n,uint32_t budget) {
  for(uint32_t i=0;i<65536;i++)head[i]=-1;
  for(uint32_t p=0;p<n;p++) {
    for(uint32_t k=0;k<SLOTS;k++){ml[p][k]=0;md[p][k]=0;}
    if(p+2>=n)continue;
    uint32_t hash=((uint32_t)input[p]*251u*251u+(uint32_t)input[p+1]*251u+input[p+2])&65535;
    int32_t c=head[hash];uint32_t best=2,count=0,max=n-p<258?n-p:258, used=0;
    while(c>=0 && p-(uint32_t)c<=32768 && used++<budget) {
      uint32_t distance=p-(uint32_t)c;
      if(input[c]==input[p] && input[c+1]==input[p+1] && input[c+2]==input[p+2] && (best<3 || input[c+best-1]==input[p+best-1])) {
        uint32_t len=match_size(p,c,max);
        if(len>best){uint32_t slot=count<SLOTS?count++:SLOTS-1;ml[p][slot]=len;md[p][slot]=distance;best=len;if(len==max)break;}
      }
      int32_t next=chain[c&32767];if(next>=c)break;c=next;
    }
    chain[p&32767]=head[hash];head[hash]=p;
  }
}
static void count_path(uint32_t start,uint32_t n,uint32_t *lf,uint32_t *df) {
  for(uint32_t i=0;i<286;i++)lf[i]=0;
  for(uint32_t i=0;i<30;i++)df[i]=0;
  lf[256]=1;
  for(uint32_t p=0;p<n;){uint32_t l=path_len[p];if(l<3){lf[input[start+p]]++;p++;}else{lf[257+length_symbol[l]]++;df[distance_symbol[path_dist[p]]]++;p+=l;}}
}
static uint32_t pick_min(uint32_t a,uint32_t b){return dp[a]<=dp[b]?a:b;}
static void parse(uint32_t start,uint32_t n,const uint32_t *lf,const uint32_t *df) {
  uint32_t lc[286],dc[30],ls=0,ds=0;
  for(uint32_t i=0;i<286;i++)ls+=lf[i];for(uint32_t i=0;i<30;i++)ds+=df[i];
  uint8_t lit_lengths[286], dist_lengths[30];
  tree(lf,286,15,lit_lengths);tree(df,30,15,dist_lengths);
  // Blend smooth frequency estimates with the actual integer code lengths.
  for(uint32_t i=0;i<286;i++)lc[i]=(uint32_t)(128.0*(lg(ls+286)-lg(lf[i]+1)))+128u*(lit_lengths[i]?lit_lengths[i]:15);
  for(uint32_t i=0;i<30;i++)dc[i]=(uint32_t)(128.0*(lg(ds+30)-lg(df[i]+1)))+128u*(dist_lengths[i]?dist_lengths[i]:15);
  dp[n]=0;sparse[0][n&511]=n;
  for(int32_t p=(int32_t)n-1;p>=0;p--) {
    uint32_t best=dp[p+1]+lc[input[start+p]], bl=1,bd=0;
    uint32_t pos=start+p;
    for(uint32_t slot=0;slot<SLOTS;slot++) {
      uint32_t max=ml[pos][slot],dist=md[pos][slot];if(max<3)continue;if(max>n-(uint32_t)p)max=n-p;
      uint32_t dcode=distance_symbol[dist],cost=dc[dcode]+256u*de[dcode];
      for(uint32_t code=0;code<29 && lb[code]<=max;code++) {
        uint32_t lo=lb[code],hi=code==28?258:lb[code+1]-1;if(hi>max)hi=max;
        uint32_t span=hi-lo+1,k=31u-(uint32_t)__builtin_clz(span);
        uint32_t index=pick_min(sparse[k][(p+lo)&511],sparse[k][(p+hi-(1u<<k)+1)&511]);
        uint32_t value=dp[index]+lc[257+code]+256u*le[code]+cost;
        if(value<best){best=value;bl=index-p;bd=dist;}
      }
    }
    dp[p]=best;path_len[p]=bl;path_dist[p]=bd;sparse[0][p&511]=p;
    for(uint32_t k=1;k<=8 && (uint32_t)p+(1u<<k)<=n+1;k++)sparse[k][p&511]=pick_min(sparse[k-1][p&511],sparse[k-1][(p+(1u<<(k-1)))&511]);
  }
}
static void emit_block(uint32_t start,uint32_t n,uint32_t final,uint32_t iterations) {
  uint32_t lf[286],df[30];uint8_t ll[286],dl[30],cl[19];uint16_t lcode[286],dcode[30],ccode[19];
  for(uint32_t p=0;p<n;) {
    uint32_t len=0,dist=0;for(uint32_t k=0;k<SLOTS;k++)if(ml[start+p][k]>len){len=ml[start+p][k];dist=md[start+p][k];}
    if(len>n-p)len=n-p;if(len<3){len=1;dist=0;}
    path_len[p]=len;path_dist[p]=dist;p+=len;
  }
  count_path(start,n,lf,df);
  for(uint32_t it=0;it<iterations;it++){parse(start,n,lf,df);count_path(start,n,lf,df);}
  tree(lf,286,15,ll);tree(df,30,15,dl);codes(ll,286,lcode);codes(dl,30,dcode);
  uint32_t nl=286,nd=30;while(nl>257 && !ll[nl-1])nl--;while(nd>1 && !dl[nd-1])nd--;
  uint8_t lens[316],rs[640];uint16_t rv[640];uint32_t rn=0,cf[19]={0};
  for(uint32_t i=0;i<nl;i++)lens[i]=ll[i];for(uint32_t i=0;i<nd;i++)lens[nl+i]=dl[i];
  for(uint32_t i=0;i<nl+nd;) {
    uint32_t v=lens[i],count=1;while(i+count<nl+nd && lens[i+count]==v)count++;i+=count;
    if(!v){while(count>=11){uint32_t k=count>138?138:count;rs[rn]=18;rv[rn++]=k-11;cf[18]++;count-=k;}if(count>=3){rs[rn]=17;rv[rn++]=count-3;cf[17]++;count=0;}}
    else {rs[rn]=v;rv[rn++]=0;cf[v]++;count--;while(count>=3){uint32_t k=count>6?6:count;rs[rn]=16;rv[rn++]=k-3;cf[16]++;count-=k;}}
    while(count--){rs[rn]=v;rv[rn++]=0;cf[v]++;}
  }
  tree(cf,19,7,cl);codes(cl,19,ccode);
  static const uint8_t order[19]={16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15};
  uint32_t nc=19;while(nc>4 && !cl[order[nc-1]])nc--;
  bits(final,1);bits(2,2);bits(nl-257,5);bits(nd-1,5);bits(nc-4,4);
  for(uint32_t i=0;i<nc;i++)bits(cl[order[i]],3);
  for(uint32_t i=0;i<rn;i++){uint32_t s=rs[i];bits(ccode[s],cl[s]);if(s>=16)bits(rv[i],s==16?2:s==17?3:7);}
  for(uint32_t p=0;p<n;) {
    uint32_t l=path_len[p],d=path_dist[p];
    if(l<3){uint32_t c=input[start+p];bits(lcode[c],ll[c]);p++;}
    else {uint32_t c=length_symbol[l],s=257+c,dsym=distance_symbol[d];bits(lcode[s],ll[s]);bits(l-lb[c],le[c]);bits(dcode[dsym],dl[dsym]);bits(d-db[dsym],de[dsym]);p+=l;}
  }
  bits(lcode[256],ll[256]);
}
// Select content-dependent block boundaries from greedy token histograms on an 8 KiB grid.
// Every trial is bounded by the maximum block size; ties retain the first candidate.
#define SPLIT_STEP 8192
#define SPLIT_COUNT ((MAX_INPUT + SPLIT_STEP - 1) / SPLIT_STEP)
static uint32_t split_hist[SPLIT_COUNT][317], split_ends[SPLIT_COUNT + 1], split_prev[SPLIT_COUNT + 1];
static double split_cost[SPLIT_COUNT + 1];
static uint32_t choose_blocks(uint32_t n,uint32_t maximum) {
  uint32_t count=(n+SPLIT_STEP-1)/SPLIT_STEP;
  for(uint32_t i=0;i<count;i++) {
    for(uint32_t s=0;s<317;s++)split_hist[i][s]=0;
    uint32_t start=i*SPLIT_STEP,end=start+SPLIT_STEP;if(end>n)end=n;
    for(uint32_t p=start;p<end;) {
      uint32_t len=0,dist=0;
      for(uint32_t k=0;k<SLOTS;k++)if(ml[p][k]>len){len=ml[p][k];dist=md[p][k];}
      if(len>end-p)len=end-p;
      if(len<3){split_hist[i][input[p]]++;p++;}
      else{uint32_t l=length_symbol[len],d=distance_symbol[dist];split_hist[i][257+l]++;split_hist[i][286+d]++;split_hist[i][316]+=le[l]+de[d];p+=len;}
    }
  }
  split_cost[0]=0;
  for(uint32_t end=1;end<=count;end++) {
    uint32_t h[317]={0};split_cost[end]=1e100;
    for(int32_t start=(int32_t)end-1;start>=0;start--) {
      uint32_t from=(uint32_t)start*SPLIT_STEP,to=end==count?n:end*SPLIT_STEP;
      if(to-from>maximum && (uint32_t)start+1<end)break;
      for(uint32_t s=0;s<317;s++)h[s]+=split_hist[start][s];
      uint32_t literals=1,distances=0,active=0;
      for(uint32_t s=0;s<286;s++){literals+=h[s];active+=h[s]!=0;}
      for(uint32_t s=286;s<316;s++)distances+=h[s];
      double bits=240.0+3.0*active+(double)h[316]+literals*lg(literals);
      if(distances)bits+=distances*lg(distances);
      for(uint32_t s=0;s<316;s++)if(h[s]>1)bits-=h[s]*lg(h[s]);
      double cost=split_cost[start]+bits;
      if(cost<split_cost[end]){split_cost[end]=cost;split_prev[end]=(uint32_t)start;}
    }
  }
  uint32_t used=0;
  for(uint32_t end=count;end;end=split_prev[end])split_ends[used++]=end==count?n:end*SPLIT_STEP;
  // Backtracking produces descending endpoints; reverse for output order.
  for(uint32_t i=0;i<used/2;i++){uint32_t t=split_ends[i];split_ends[i]=split_ends[used-1-i];split_ends[used-1-i]=t;}
  return used;
}
__attribute__((export_name("input_ptr"))) uint32_t input_ptr(void){return (uint32_t)(uintptr_t)input;}
__attribute__((export_name("output_ptr"))) uint32_t output_ptr(void){return (uint32_t)(uintptr_t)output;}
__attribute__((export_name("compress"))) uint32_t compress(uint32_t n,uint32_t block,uint32_t iterations,uint32_t budget) {
  if(n>MAX_INPUT || block<1024 || block>MAX_BLOCK || iterations>8 || budget>512)return 0;
  for(uint32_t c=0;c<29;c++){uint32_t end=c==28?258:lb[c+1]-1;for(uint32_t i=lb[c];i<=end;i++)length_symbol[i]=c;}
  for(uint32_t c=0;c<30;c++){uint32_t end=c==29?32768:db[c+1]-1;for(uint32_t i=db[c];i<=end;i++)distance_symbol[i]=c;}
  matches(n,budget);out_at=0;bit_buffer=0;bit_count=0;
  output[out_at++]=0x78;output[out_at++]=0xda;
  if(!n)emit_block(0,0,1,iterations);
  uint32_t cuts=choose_blocks(n,block),start=0;
  for(uint32_t i=0;i<cuts;i++){uint32_t end=split_ends[i];emit_block(start,end-start,end==n,iterations);start=end;}
  if(bit_count)output[out_at++]=bit_buffer&255;
  uint32_t a=1,b=0;for(uint32_t p=0;p<n;){uint32_t end=p+5552<n?p+5552:n;while(p<end){a+=input[p++];b+=a;}a%=65521;b%=65521;}
  uint32_t sum=(b<<16)|a;output[out_at++]=sum>>24;output[out_at++]=sum>>16;output[out_at++]=sum>>8;output[out_at++]=sum;
  return out_at;
}
