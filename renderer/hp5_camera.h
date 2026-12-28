// The world vertex shaders transform row vectors by c0..c3. Static meshes
// can bake a model transform into these registers, so vote across draws.
struct Camera {
 struct Matrix { float a[4][4]{}; };
 struct Candidate { Matrix vp; unsigned votes; };
 Candidate pool[12]{};
 Matrix prior{}, transform{}, drawVP{};
 unsigned count{}, strongest{}, observations{};
 bool valid{}, history{};
 float fov=1.f;
 void begin() { count=strongest=observations=0; valid=false; }
 template<typename View>
 void observe(const void* constants,const View& v,unsigned width,unsigned height){
   Matrix m;
   std::memcpy(&m,constants,sizeof(m));
   float norm=0;
   for(unsigned i=0;i<3;i++) norm+=m.a[i][3]*m.a[i][3];
   if(!(norm>.99f && norm<1.01f) || v.z_max<=v.z_min) return;
   for(auto& row:m.a) {
     for(float a:row) if(!std::isfinite(a)) return;
     for(unsigned i=0;i<2;++i){
       float scale=float(v.xy_extent[i])/float(i?height:width);
       float offset=2.f*float(v.xy_offset[i])/float(i?height:width)+scale-1.f;
       row[i]=(row[i]*v.ndc_scale[i]+row[3]*v.ndc_offset[i])*scale+row[3]*(i?-offset:offset);
     }
     row[2]=(row[2]*v.ndc_scale[2]+row[3]*v.ndc_offset[2])*(v.z_max-v.z_min)+row[3]*v.z_min;
   }
   drawVP=m;
   ++observations;
   unsigned least=0;
   for(unsigned i=0;i<count;++i){
     if(!std::memcmp(&pool[i].vp,&m,sizeof(m))){
       if(++pool[i].votes>pool[strongest].votes) strongest=i;
       return;
     }
     if(pool[i].votes<pool[least].votes) least=i;
   }
   if(count<12) pool[count++]={m,1};
   else if(least!=strongest) pool[least]={m,1};
 }
 // Solve currentVP * transform = previousVP at double precision.
 static bool solve(const Matrix& current,const Matrix& old,Matrix& result){
   double rows[4][8]{};
   for(int i=0;i<4;i++) for(int j=0;j<4;j++){
     rows[i][j]=current.a[i][j]; rows[i][j+4]=old.a[i][j];
   }
   for(int j=0;j<4;j++){
     int pivot=j;
     for(int i=j+1;i<4;i++) if(std::abs(rows[i][j])>std::abs(rows[pivot][j])) pivot=i;
     if(std::abs(rows[pivot][j])<1e-9) return false;
     if(pivot!=j) std::swap(rows[pivot],rows[j]);
     double factor=rows[j][j];
     for(double& a:rows[j]) a/=factor;
     for(int i=0;i<4;i++) if(i!=j){
       factor=rows[i][j];
       for(int k=0;k<8;k++) rows[i][k]-=factor*rows[j][k];
     }
   }
   for(int i=0;i<4;i++) for(int j=0;j<4;j++){
     if(!std::isfinite(rows[i][j+4])) return false;
     result.a[i][j]=float(rows[i][j+4]);
   }
   return true;
 }
 bool finish(bool reset){
   if(!count || pool[strongest].votes<8 || pool[strongest].votes*3<observations){
     history=false; return reset;
   }
   auto& m=pool[strongest].vp;
   float sy=0,alignment=0;
   for(int i=0;i<3;i++){
     sy+=m.a[i][1]*m.a[i][1];
     alignment+=m.a[i][3]*prior.a[i][3];
   }
   float nextFov=2.f*std::atan2(1.f,std::sqrt(sy));
   if(history && !reset){
     valid=solve(m,prior,transform);
     // A cut invalidates the temporal history, including on teleports.
     if(!valid || alignment<.88f || std::abs(nextFov-fov)>.18f ||
        std::abs(transform.a[2][3])>80.f || std::abs(transform.a[2][0])>120.f ||
        std::abs(transform.a[2][1])>120.f) reset=true;
   }
   fov=nextFov;prior=m;history=true;
   return reset;
 }
};
