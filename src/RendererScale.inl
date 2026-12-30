// Included by Renderer.cpp: context-owned resources, no gameplay or scene policy.

bool Renderer::SetRectAreaLight(const RectAreaLight* light) {
    JudasRender::RectFrame frame{};
    const bool valid = !light || JudasRender::PrepareRectAreaLight(*light, frame);
    SetMeshGlobals([&](auto loc) {
        // Zero width is also the default on a freshly linked program.
        if (!light || !valid) {
            glUniform4f(loc("uRectRightWidth"), 0, 0, 0, 0);
            return;
        }
        const auto& r = frame.right;
        const auto& n = frame.normal;
        glUniform4f(loc("uRectRightWidth"), r.x, r.y, r.z, light->size.x);
        glUniform4f(loc("uRectNormalHeight"), n.x, n.y, n.z, light->size.y);
        glUniform3fv(loc("uRectCentre"), 1, glm::value_ptr(light->centre));
        glUniform3fv(loc("uRectRadiance"), 1, glm::value_ptr(light->radiance));
    });
    return valid;
}

void Renderer::SetDynamicLights(const std::vector<DynamicLight>& lights){
 JUDAS_PROFILE_SCOPE("Light tile selection/upload");
 GLint viewport[4];glGetIntegerv(GL_VIEWPORT,viewport);
 const auto* policy=std::getenv("JUDAS_LIGHT_LISTS");
 const bool storage=m_render->lightStorageVariant;
 const bool gpuBins=storage&&!m_render->lightStorageUnavailable&&((policy&&std::strcmp(policy,"compute")==0)||((!policy||std::strcmp(policy,"auto")==0)&&lights.size()>=128));
 m_lightGrid.Build(lights,m_view,m_projection,unsigned(std::max(1,viewport[2])),unsigned(std::max(1,viewport[3])),!gpuBins);
 m_render->lightStorageReady=false;
 SetMeshGlobals([&](auto loc){
     glUniform4f(loc("uLightViewport"),float(viewport[0]),float(viewport[1]),float(viewport[2]),float(viewport[3]));
     glUniform1i(loc("uHasDynamicLights"),m_lightGrid.visible!=0);
     glUniform1i(loc("uUseLightStorage"),0);
 });
 m_stats.shadowBytes=ShadowStorageBytes();
 if(!m_lightGrid.visible){m_stats.dynamicLights=0;m_stats.lightRejected+=m_lightGrid.rejected;return;}
 m_stats.dynamicLights=m_lightGrid.visible;m_stats.lightRejected+=m_lightGrid.rejected;m_stats.lightTileOverflow+=m_lightGrid.overflow;m_stats.maxTileLights=std::max(m_stats.maxTileLights,m_lightGrid.maxPerTile);
 if(storage){
  std::string error;
  if(m_render->lightLists.Upload(m_lightGrid,gpuBins,m_capabilities,error)){
   m_render->lightStorageReady=true;
   SetMeshGlobals([&](auto loc){
       glUniform1i(loc("uUseLightStorage"),1);
   });
   m_stats.lightBytes=m_render->lightLists.AllocatedBytes();m_stats.uploadedBytes+=m_lightGrid.texels.size()*sizeof(glm::vec4);++m_stats.uploadCalls;return;
  }
  m_render->lightStorageUnavailable=true;
  std::fprintf(stderr,"Lighting storage fallback: %s\n",error.c_str());
  if(gpuBins){
   m_lightGrid.Build(lights,m_view,m_projection,unsigned(std::max(1,viewport[2])),unsigned(std::max(1,viewport[3])));
   if(m_render->lightLists.Upload(m_lightGrid,false,m_capabilities,error)){m_render->lightStorageReady=true;m_stats.lightBytes=m_render->lightLists.AllocatedBytes();return;}
  }
  throw std::runtime_error("Lighting storage publication failed: "+error);
 }
 const unsigned rows=std::max(1u,unsigned((m_lightGrid.texels.size()+1023)/1024));m_lightGrid.texels.resize(size_t(rows)*1024);
 if(!m_lightTexture)glGenTextures(1,&m_lightTexture);
 glActiveTexture(GL_TEXTURE14);glBindTexture(GL_TEXTURE_2D,m_lightTexture);
 if(rows>m_lightTextureRows){m_lightTextureRows=rows;glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA32F,1024,GLsizei(rows),0,GL_RGBA,GL_FLOAT,nullptr);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);}
 glTexSubImage2D(GL_TEXTURE_2D,0,0,0,1024,GLsizei(rows),GL_RGBA,GL_FLOAT,m_lightGrid.texels.data());m_stats.uploadedBytes+=size_t(rows)*1024*sizeof(glm::vec4);++m_stats.uploadCalls;glActiveTexture(GL_TEXTURE0);
 m_stats.lightBytes=size_t(m_lightTextureRows)*1024*sizeof(glm::vec4);
}
void Renderer::BeginMeshBatch(){
 if(m_collectingBatch)return;
 m_render->submission.Clear();m_collectingBatch=true;
}
void Renderer::QueueMeshInstance(MeshHandle mesh,TextureHandle texture,const glm::mat4& model,glm::vec4 tint,unsigned lod,unsigned reliefLevel,
                                 float shadowAlpha,const std::vector<MaterialBinding>& bindings,bool bindingsStable){
 const auto started=m_render->submissionTimings.Start();
 const bool reversed=glm::determinant(glm::mat3(model))<0;
 const bool flush=m_render->orderedInstances?m_render->submission.AddOrdered(mesh,texture,model,tint,lod,reversed,bindings,reliefLevel):
                       m_render->submission.Add(mesh,texture,model,tint,lod,reversed,bindings,shadowAlpha,bindingsStable,reliefLevel);
 m_render->submissionTimings.Queue(started,m_shadowPassActive);
 if(flush){
     EndMeshBatch();BeginMeshBatch();
 }
}
namespace {
// Keep the ordinary path if bounds are unknown or cross the eye.
// For a visible point, |x/w| and |y/w| <= 1,
// so variation in w can add at most extent.w to either clip-space radius
// before division by the nearest w. This also covers orthographic cameras.
bool SmallFootprint(const VisualBounds& bounds, const glm::mat4& clip, float pixels,
                    float minDistance = 0.f) {
    if (!bounds.Valid()) return false;
    const auto half = (bounds.max - bounds.min) * .5f;
    const auto center = clip * glm::vec4(bounds.min + half, 1.f);
    const auto extent = glm::abs(clip[0]) * half.x + glm::abs(clip[1]) * half.y +
                        glm::abs(clip[2]) * half.z;
    const float nearest = center.w - extent.w;
    if (!(nearest > minDistance) || !std::isfinite(nearest)) return false;
    // Heuristic from overlapping, individually submitted meshes.
    // Use pixels so a larger target can keep a useful occluder.
    constexpr float minPixels = 128.f * 128.f;
    return (extent.x + extent.w) * (extent.y + extent.w) * pixels <
           minPixels * nearest * nearest;
}

// Consume only adjacent, already-visible page batches. No material sort,
// approximate depth or cached transforms. One command addresses one slice
// and the corresponding unmodified instance, even at coplanar ties.
template<typename Resolve>
JudasRender::DistantRun PackPageRun(const JudasRender::OpaqueBatch* batches, std::size_t limit,
                                       const glm::mat4& clip, float pixels, float minDistance, bool shadow,
                                       std::vector<std::byte>& upload, Resolve resolve) {
    using namespace JudasRender;
    const auto& first=batches[0];
    const auto* root=resolve(first.mesh);
    if (!root || !root->geometryPage) return {};
    unsigned count=0;
    for (; count<limit; ++count) {
        const auto& batch=batches[count];
        if (batch.instances.size()!=1 || batch.lod || !batch.bindings.empty() || batch.shadowAlpha!=1.f ||
            batch.instances.front().tint.a!=1.f || batch.reversed!=first.reversed ||
            batch.texture.id!=first.texture.id || batch.texture.generation!=first.texture.generation)
            break;
        const auto* mesh=resolve(batch.mesh);
        if (!mesh || mesh->geometryPage!=root->geometryPage || mesh->mutableVertices ||
            (!shadow && !SmallFootprint(mesh->bounds,clip*batch.instances.front().model,pixels,minDistance)))
            break;
    }
    // Short shadow runs are cheaper to keep on the model-uniform path.
    if (count<(shadow ? 4u : 2u)) return {};
    const auto commandOffset=count*sizeof(MeshInstance);
    upload.resize(commandOffset + count*sizeof(IndexedCommand));
    unsigned triangles=0;
    for (unsigned i=0;i<count;++i) {
        const auto& batch=batches[i];
        const auto* mesh=resolve(batch.mesh);
        const IndexedCommand command{unsigned(mesh->indexCount),1,mesh->firstIndex,mesh->baseVertex,i};
        std::memcpy(upload.data()+i*sizeof(MeshInstance),batch.instances.data(),sizeof(MeshInstance));
        std::memcpy(upload.data()+commandOffset+i*sizeof(command),&command,sizeof(command));
        triangles+=command.count/3;
    }
    return {commandOffset,count,triangles};
}
} // namespace

// Only base colour, metallic and roughness may vary within a surface draw.
template<class Material>
static bool SameSurfaceMaps(const Material& a,const Material& b){
    const auto& x=a.definition;
    const auto& y=b.definition;
    if(x.doubleSided!=y.doubleSided || x.flipV!=y.flipV || x.uvScale!=y.uvScale ||
       x.uvOffset!=y.uvOffset || x.emissive!=y.emissive || x.emissiveIntensity!=y.emissiveIntensity ||
       x.normalStrength!=y.normalStrength || x.occlusionStrength!=y.occlusionStrength)return false;
    for(unsigned k=0;k<5;++k){
        const auto& m=x.maps[k];
        const auto& n=y.maps[k];
        if(a.textures[k].id!=b.textures[k].id || a.textures[k].generation!=b.textures[k].generation ||
           m.uvSet!=n.uvSet || m.scale!=n.scale || m.offset!=n.offset || m.rotation!=n.rotation ||
           m.sampler.wrapS!=n.sampler.wrapS || m.sampler.wrapT!=n.sampler.wrapT ||
           m.sampler.minFilter!=n.sampler.minFilter || m.sampler.magFilter!=n.sampler.magFilter)return false;
    }
    return true;
}

void Renderer::EndMeshBatch(){
 if(!m_collectingBatch)return;
 m_collectingBatch=false;
 if(m_render->submission.Batches().empty())return;
 JUDAS_PROFILE_SCOPE("Opaque instance submission");RendererProfileScope gpu(*this,"Opaque instances");
 // Size persistent pages from the actual pass working set, rather than the
 // largest tiny draw. This avoids forcing reuse waits between material groups.
 // Bound the extra vertex work. Detailed models still benefit from occlusion
 // by simple world geometry without being submitted twice themselves.
 const auto cheapMesh=[](const auto& mesh){
     return (mesh.indexCount?mesh.indexCount:mesh.vertexCount)<=3*1024;
 };
 const bool candidate=m_capabilities.modernTier&&!m_nativeMesh&&!m_shadowPassActive&&
     !m_render->orderedInstances&&!m_nativeTransparent&&!m_terrainGrid&&!m_terrainMaterial&&
     m_render->submission.Batches().size()>=2;
 std::size_t workingSet=0,cheapInstances=0;
 bool hasSingles=false;
 for(const auto& batch:m_render->submission.Batches()){
     const auto bytes=batch.instances.size()*sizeof(Instance);
     if(candidate){
         const auto* mesh=GetMesh(batch.mesh);
         if(mesh&&cheapMesh(*mesh)){
             cheapInstances+=batch.instances.size();
             hasSingles|=batch.instances.size()==1;
         }
     }
     const auto aligned=(workingSet+255)&~std::size_t(255);
     workingSet=bytes>=JudasRender::StreamArena::PageBytes||aligned>JudasRender::StreamArena::PageBytes-bytes?
         JudasRender::StreamArena::PageBytes:aligned+bytes;
 }
 bool prepass=false;
 if(cheapInstances>=256&&glIsEnabled(GL_DEPTH_TEST)&&!glIsEnabled(GL_BLEND)&&
    !glIsEnabled(GL_STENCIL_TEST)&&!glIsEnabled(GL_POLYGON_OFFSET_FILL)){
     GLint func=0;
     GLboolean write=0,color[4]={};
     glGetIntegerv(GL_DEPTH_FUNC,&func);
     glGetBooleanv(GL_DEPTH_WRITEMASK,&write);
     glGetBooleanv(GL_COLOR_WRITEMASK,color);
     prepass=func==GL_LESS&&write&&color[0]&&color[1]&&color[2]&&color[3];
 }
 // Keep repeated batches and large singletons in the existing prepass.
 // Grouping uses the same footprint bound independently. Exclude the near
 // field even for tiny props, using the camera's own scale and projection.
 const bool group=candidate && hasSingles && m_render->geometry.LiveBytes() &&
     m_projection[3][3]==0.f && m_projection[2][3]==-1.f && !m_flushingBlends;
 const float minDistance=group ? 32.f*m_projection[3][2]/(m_projection[2][2]-1.f) : 0.f;
 const auto* filter=prepass&&hasSingles?std::getenv("JUDAS_FILTER_SINGLE_DEPTH"):nullptr;
 const bool filterDepth=prepass&&hasSingles&&(!filter||std::strcmp(filter,"0")!=0);
 float viewportPixels=0;
 glm::mat4 clipFromWorld(1.f);
 if(filterDepth||group){
     GLint viewport[4];
     glGetIntegerv(GL_VIEWPORT,viewport);
     viewportPixels=float(viewport[2])*float(viewport[3]);
     clipFromWorld=m_projection*m_view;
 }
 m_render->instanceArena.SetWorkingSetHint(prepass?std::min<std::size_t>(
     JudasRender::StreamArena::PageBytes,workingSet*2):workingSet);
 if(!m_nativeMesh&&!m_instanceBuffer)glGenBuffers(1,&m_instanceBuffer);
 // An opaque depth draw only consumes geometry and sidedness. Keep
 // material boundaries for colour, masks, authored parts and relief.
 const auto depthClass=[&](const JudasRender::OpaqueBatch& b)->int {
     if(b.instances.size()<2 || b.bindings.size()!=1 || b.reliefLevel)return -1;
     const auto& binding=b.bindings.front();
     if(!ValidMaterial(binding.handle))return -1;
     const auto& material=m_materials[binding.handle.id].definition;
     if(binding.overrides.alpha.value_or(material.alpha)!=MaterialAlpha::Opaque ||
        material.relief==MaterialDefinition::Relief::Displacement)return -1;
     return material.model!=MaterialModel::Legacy &&
            !binding.overrides.doubleSided.value_or(material.doubleSided);
 };
 const auto submit=[&](bool depthOnly){
 const auto& batches=m_render->submission.Batches();
#if !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
 GLint previousIndirect=0;
 bool boundIndirect=false;
#endif
 for(std::size_t i=0;i<batches.size();++i){
  const auto& batch=batches[i];
  auto* mesh=GetMesh(batch.mesh);
  if(!mesh||(depthOnly&&!cheapMesh(*mesh)))continue;
  if(depthOnly && filterDepth && viewportPixels>0 && batch.instances.size()==1 &&
     SmallFootprint(mesh->bounds,clipFromWorld*batch.instances.front().model,viewportPixels))
      continue;
  auto bytes=batch.instances.size()*sizeof(Instance);
  if(m_nativeMesh){
      // Vulkan: the instance array is transient frame data bound by offset.
      m_nativeMesh->instances=JudasVulkan::Gfx::AllocateTransient(std::uint32_t(bytes));
      std::memcpy(m_nativeMesh->instances.data,batch.instances.data(),bytes);
      m_stats.instanceBytes=std::max(m_stats.instanceBytes,bytes);m_stats.uploadedBytes+=bytes;++m_stats.uploadCalls;
      m_submittingBatch=true;m_activeInstances=unsigned(batch.instances.size());m_activeBatchReversed=batch.reversed;m_activeBatchLod=batch.lod;m_activeReliefLevel=batch.reliefLevel;
      DrawMeshBound(batch.mesh,{0,0,0},{1,0,0,0},{1,1,1},batch.texture,{1,1,1},1,nullptr,nullptr,batch.bindings);
      m_submittingBatch=false;continue;
  }
  // Shadow vertices consume only the model matrix. For a singleton use
  // the existing uniform path, keeping the queued LOD, winding and mask.
  // The native Vulkan branch above owns a separate instance layout.
  auto& run=m_render->distantRun;
  // A packed page holds only immutable indexed geometry without materials,
  // skins or LODs. Depth has no camera footprint threshold.
  if(m_shadowPassActive && batches.size()-i>=4 && batch.instances.size()==1 && mesh->geometryPage &&
     !m_render->orderedInstances && !m_terrainGrid && !m_terrainMaterial &&
     !batch.texture.IsValid() && !JudasVulkan::Active()){
      const auto limit=std::min<std::size_t>(m_render->geometry.DrawLimit(),batches.size()-i);
      run=PackPageRun(&batch,limit,clipFromWorld,0,0,true,m_render->distantUpload,
                         [&](auto handle){return GetMesh(handle);});
  }
  if(m_shadowPassActive && batch.instances.size()==1 && !run.commands){
      m_render->singleShadowModel=batch.instances.front().model;
      m_submittingBatch=true;
      m_activeInstances=1;
      m_activeBatchReversed=batch.reversed;
      m_activeBatchLod=batch.lod;
      m_activeReliefLevel=batch.reliefLevel;
      DrawMeshBound(batch.mesh,{0,0,0},{1,0,0,0},{1,1,1},batch.texture,{1,1,1},batch.shadowAlpha,nullptr,nullptr,batch.bindings);
      m_submittingBatch=false;
      continue;
  }
  const void* source=batch.instances.data();
  std::size_t instanceCount=batch.instances.size();
  if(batch.instances.size()>1 && (depthOnly||m_shadowPassActive) && m_capabilities.modernTier && !JudasVulkan::Active() && !m_render->orderedInstances &&
     !m_terrainGrid && !m_terrainMaterial && mesh->primitives.empty() && mesh->lods.empty() &&
     i+1<batches.size()){
      const int cull=depthClass(batch);
      if(cull>=0){
          auto& joined=m_render->depthInstances;
          while(i+1<batches.size()){
              const auto& next=batches[i+1];
              if(next.mesh.id!=batch.mesh.id || next.mesh.generation!=batch.mesh.generation ||
                 next.reversed!=batch.reversed || depthClass(next)!=cull ||
                 instanceCount+next.instances.size()>JudasRender::StreamArena::PageBytes/sizeof(Instance))break;
              if(source==batch.instances.data())joined.assign(batch.instances.begin(),batch.instances.end());
              joined.insert(joined.end(),next.instances.begin(),next.instances.end());
              source=joined.data();
              instanceCount=joined.size();
              bytes=instanceCount*sizeof(Instance);
              ++i;
          }
      }
  }
  // Only widen the upload once a second compatible batch is found.
  // Preserve queue order and leave the ordinary instance ABI untouched.
  using SurfaceInstance=JudasRender::RendererInfrastructure::SurfaceInstance;
  GLint factors=-1;
  if(batch.instances.size()>1 && candidate && !depthOnly && m_solidProgram && !JudasVulkan::Active() && !m_flushingBlends &&
     mesh->primitives.empty() && mesh->lods.empty() && !batch.texture.IsValid() && i+1<batches.size()){
      const auto surface=[&](const JudasRender::OpaqueBatch& b)->const GpuMaterial*{
          if(depthClass(b)<0 || b.texture.IsValid())return nullptr;
          const auto& bind=b.bindings.front();
          const auto& o=bind.overrides;
          if(bind.failed || bind.hairShading || o.alpha || o.alphaCutoff || o.doubleSided ||
             o.baseColor || o.metallic || o.roughness || o.emissive || o.emissiveIntensity ||
             o.normalStrength || o.occlusionStrength || o.uvScale || o.uvOffset ||
             std::any_of(bind.textureOverrides.begin(),bind.textureOverrides.end(),[](bool v){return v;}))return nullptr;
          const auto& gpu=m_materials[bind.handle.id];
          const auto& m=gpu.definition;
          if(m.model!=MaterialModel::PBR || m.baseColor.a!=1.f || m.relief!=MaterialDefinition::Relief::Off ||
             !std::all_of(b.instances.begin(),b.instances.end(),[](const auto& v){return v.tint.a==1.f;}))return nullptr;
          return &gpu;
      };
      auto& packed=m_render->surfaceInstances;
      const auto append=[&](const auto& items,const auto& m){
          for(const auto& v:items)packed.push_back({v,m.baseColor,{m.metallic,m.roughness}});
      };
      if(const auto* first=surface(batch)){
          while(i+1<batches.size()){
              const auto& next=batches[i+1];
              if(next.mesh.id!=batch.mesh.id || next.mesh.generation!=batch.mesh.generation ||
                 next.reversed!=batch.reversed ||
                 instanceCount+next.instances.size()>JudasRender::StreamArena::PageBytes/sizeof(SurfaceInstance))break;
              const auto* other=surface(next);
              if(!other || !SameSurfaceMaps(*first,*other))break;
              if(factors<0){
                  factors=m_render->meshLocations[true].instanceFactors;
                  if(factors<0)break;
                  packed.clear();
                  append(batch.instances,first->definition);
              }
              append(next.instances,other->definition);
              source=packed.data();
              instanceCount=packed.size();
              bytes=instanceCount*sizeof(SurfaceInstance);
              ++i;
          }
      }
  }
  if(group&&!depthOnly&&viewportPixels>0&&minDistance>0&&mesh->geometryPage&&
     !(m_activeTarget.IsValid()&&batch.texture.IsValid()&&batch.texture.id==RenderTargetTexture(m_activeTarget).id)){
      const auto limit=std::min<std::size_t>(m_render->geometry.DrawLimit(),batches.size()-i);
      run=PackPageRun(&batch,limit,clipFromWorld,viewportPixels,minDistance,false,
                         m_render->distantUpload,[&](auto handle)->GpuMesh*{
                             auto* candidate=GetMesh(handle);
                             if(candidate)for(auto h:candidate->materials)
                                 if(ValidMaterial(h)&&m_materials[h.id].definition.relief==MaterialDefinition::Relief::Displacement)return nullptr;
                             return candidate;
                         });
  }
  if(run.commands){
      source=m_render->distantUpload.data();
      bytes=m_render->distantUpload.size();
      i+=run.commands-1;
  }
  JudasRender::StreamSlice slice;std::string error;
  if(!m_render->instanceArena.Upload(source,bytes,m_render->persistentUploads&&m_capabilities.modernTier&&m_capabilities.bufferStorage,slice,error)){
      // Preserve the draw if an optional streaming facility fails. Orphaned
      // storage has the same ownership and ordering as the portable renderer.
      std::fprintf(stderr,"Instance arena fallback; persistent uploads disabled for this renderer: %s\n",error.c_str());
      m_render->persistentUploads=false;
      glBindBuffer(GL_ARRAY_BUFFER,m_instanceBuffer);
      glBufferData(GL_ARRAY_BUFFER,GLsizeiptr(bytes),source,GL_STREAM_DRAW);
      slice={m_instanceBuffer,0};
  }
  glBindVertexArray(mesh->vao);glBindBuffer(GL_ARRAY_BUFFER,slice.buffer);
#if !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
  if(run.commands){
      if(!boundIndirect)glGetIntegerv(GL_DRAW_INDIRECT_BUFFER_BINDING,&previousIndirect);
      boundIndirect=true;
      glBindBuffer(GL_DRAW_INDIRECT_BUFFER,slice.buffer);
      run.offset+=slice.offset;
  }
#endif
  m_stats.instanceBytes=std::max(m_stats.instanceBytes,bytes);
  m_stats.uploadedBytes+=bytes;++m_stats.uploadCalls;
  const auto stride=factors>=0?sizeof(SurfaceInstance):sizeof(Instance);
  if(factors>=0){
      glUseProgram(m_solidProgram);
      glUniform1i(factors,1);
      glEnableVertexAttribArray(14);
      glVertexAttribPointer(14,4,GL_FLOAT,GL_FALSE,stride,reinterpret_cast<void*>(slice.offset+offsetof(SurfaceInstance,base)));
      glVertexAttribDivisor(14,1);
      glEnableVertexAttribArray(15);
      glVertexAttribPointer(15,2,GL_FLOAT,GL_FALSE,stride,reinterpret_cast<void*>(slice.offset+offsetof(SurfaceInstance,surface)));
      glVertexAttribDivisor(15,1);
  }
  for(unsigned c=0;c<4;++c){glEnableVertexAttribArray(9+c);glVertexAttribPointer(9+c,4,GL_FLOAT,GL_FALSE,stride,reinterpret_cast<void*>(slice.offset+sizeof(glm::vec4)*c));glVertexAttribDivisor(9+c,1);}
  glEnableVertexAttribArray(13);glVertexAttribPointer(13,4,GL_FLOAT,GL_FALSE,stride,reinterpret_cast<void*>(slice.offset+offsetof(Instance,tint)));glVertexAttribDivisor(13,1);
  m_submittingBatch=true;m_activeInstances=run.commands?run.commands:unsigned(instanceCount);m_activeBatchReversed=batch.reversed;m_activeBatchLod=batch.lod;m_activeReliefLevel=batch.reliefLevel;
  m_activeBatchSolid=m_solidProgram && !depthOnly && !m_shadowPassActive &&
      std::all_of(batch.instances.begin(),batch.instances.end(),[](const auto& item){return item.tint.a==1.f;});
  const auto before=m_stats.drawCalls;
  DrawMeshBound(batch.mesh,{0,0,0},{1,0,0,0},{1,1,1},batch.texture,{1,1,1},batch.shadowAlpha,nullptr,nullptr,batch.bindings);
  if(factors>=0){
      glUseProgram(m_solidProgram);
      glUniform1i(factors,0);
      glBindVertexArray(mesh->vao);
      glDisableVertexAttribArray(14);
      glDisableVertexAttribArray(15);
  }
  run={};
  if(depthOnly&&batch.instances.size()==1)m_stats.singleDepthDraws+=m_stats.drawCalls-before;
  m_submittingBatch=false;glBindVertexArray(mesh->vao);for(unsigned c=9;c<=13;++c){glDisableVertexAttribArray(c);glVertexAttribDivisor(c,0);}
 }
#if !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
 if(boundIndirect)glBindBuffer(GL_DRAW_INDIRECT_BUFFER,GLuint(previousIndirect));
#endif
 };
 if(prepass){
     JUDAS_PROFILE_SCOPE("Opaque depth prepass");
     RendererProfileScope depthGPU(*this,"Opaque depth prepass");
     const auto draws=m_stats.drawCalls, triangles=m_stats.triangles;
     // Push provisional depths away from the eye. The original LESS pass
     // replaces them in submission order, preserving first-wins coplanar ties.
     GLfloat factor=0,units=0;
     glGetFloatv(GL_POLYGON_OFFSET_FACTOR,&factor);
     glGetFloatv(GL_POLYGON_OFFSET_UNITS,&units);
     glUseProgram(m_shaderProgram);
     const auto depthUniform=MaterialUniform("uOpaqueDepthOnly");
     glUniform1i(depthUniform,1);
     glColorMask(GL_FALSE,GL_FALSE,GL_FALSE,GL_FALSE);
     glEnable(GL_POLYGON_OFFSET_FILL);
     glPolygonOffset(0,4);
     submit(true);
     glDisable(GL_POLYGON_OFFSET_FILL);
     glPolygonOffset(factor,units);
     glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
     glUseProgram(m_shaderProgram);
     glUniform1i(depthUniform,0);
     m_stats.depthDraws+=m_stats.drawCalls-draws;
     m_stats.depthTriangles+=m_stats.triangles-triangles;
 }
 if(!m_shadowPassActive&&!m_render->orderedInstances&&!m_nativeTransparent){
     JUDAS_PROFILE_SCOPE("Opaque instance colour");
     RendererProfileScope colourGPU(*this,"Opaque instance colour");
     submit(false);
 }else submit(false);
 if(!m_nativeMesh)glBindVertexArray(0);
 m_render->submission.Clear();
}

bool Renderer::SetGraphicsQuality(const GraphicsQuality& quality, std::string& error, glm::ivec2 outputSize) {
 if(!SupportsGraphicsQuality()||m_shadowPassActive||m_activeTarget.IsValid()){
  error="Graphics quality requires the shared renderer at a frame boundary";return false;
 }
 if(std::max(quality.shadowResolution,quality.SunShadowResolution())>
    unsigned(std::max(0,m_capabilities.limits.textureSize))){
  error="Shadow resolution exceeds the current device texture limit";return false;
 }
 if(quality.SunShadowResolution()!=quality.shadowResolution&&!SupportsIndependentShadowResolution()){
  error="Independent shadow resolutions require 18 fragment texture units";return false;
 }
 if(quality.materialAnisotropy>m_maxMaterialAnisotropy){
  error="Material anisotropy exceeds the current device sampler limit";return false;
 }
 RenderTargetHandle stagedMain;
 if(quality.renderScale!=1.f&&outputSize.x>0&&outputSize.y>0){
  const auto size=ScaledMainViewSize(outputSize,quality.renderScale);
  if(RenderTargetSize(m_scaledMainView)!=size){
   stagedMain=CreateRenderTarget(size.x,size.y,error,true);
   if(!stagedMain.IsValid())return false;
  }
 }
 if(m_shadowLayers&&(quality.shadowResolution!=m_graphicsQuality.shadowResolution||
                     quality.SunShadowResolution()!=m_graphicsQuality.SunShadowResolution())){
  const unsigned limit=quality.localShadowBudget?unsigned(kLocalShadowBase)+6*quality.localShadowBudget:
                       quality.directionalCascades;
  const unsigned layers=std::min(m_shadowLayers,limit);
  if(!AllocateShadowLayers(layers,quality,false)){
   if(stagedMain.IsValid()){DestroyRenderTarget(stagedMain);m_targets.pop_back();}
   error="Could not allocate the requested shadow depth array";return false;
  }
  m_shadowContentValid.fill(false);
  m_render->shadowCache.Clear();
 }
 if(stagedMain.IsValid()||quality.renderScale==1.f)ReplaceMainViewTarget(stagedMain);
 m_mainViewError.clear();
 m_failedMainViewSize={};
 if(quality.softShadows!=m_graphicsQuality.softShadows){
  SetMeshGlobals([&](auto loc){
      glUniform1i(loc("uFastShadows"),!quality.softShadows);
  });
 }
 if(quality.materialAnisotropy!=m_graphicsQuality.materialAnisotropy)
  for(const auto& entry:m_anisotropicSamplers)
   if(entry.second)glSamplerParameterf(entry.second,kMaterialAnisotropyParameter,float(quality.materialAnisotropy));
 if(quality.decorativeDensity!=m_graphicsQuality.decorativeDensity)
  m_render->shadowCache.Clear();
 m_graphicsQuality=quality;
 m_rejectedShadowLayers=0;
 return true;
}

bool Renderer::ReserveShadowLayers(unsigned layers){
 layers=std::min(layers,unsigned(kShadowMapCount));
 if(!m_shadowsEnabled||layers<=m_shadowLayers)return true;
 if(m_rejectedShadowLayers&&layers>=m_rejectedShadowLayers)return false;
 if(AllocateShadowLayers(layers,m_graphicsQuality,true))return true;
 m_rejectedShadowLayers=layers;
 std::fprintf(stderr,"Cannot grow shadow depth storage to %u layers at %u pixels\n",
              layers,m_graphicsQuality.shadowResolution);
 return false;
}

std::size_t Renderer::ShadowStorageBytes() const {
 const auto local=m_graphicsQuality.shadowResolution;
 if(!m_directionalShadowArray)return size_t(m_shadowLayers)*local*local*4;
 const auto sun=m_graphicsQuality.SunShadowResolution();
 const auto directionalLayers=std::min(unsigned(kLocalShadowBase),m_shadowLayers);
 return (size_t(directionalLayers)*sun*sun+size_t(m_shadowLayers-directionalLayers)*local*local)*4;
}

bool Renderer::AllocateShadowLayers(unsigned layers,const GraphicsQuality& quality,bool preserve){
 const bool split=quality.SunShadowResolution()!=quality.shadowResolution;
 bool cubeViews=false;
#if !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
 cubeViews=m_capabilities.modernTier&&m_capabilities.textureViews&&m_capabilities.limits.fragmentTextureUnits>16;
#endif
 if(cubeViews&&layers>kLocalShadowBase)layers=std::min(unsigned(kShadowMapCount),((layers+5)/6)*6);
 const unsigned directionalLayers=split?std::min(layers,unsigned(kLocalShadowBase)):0;
 const unsigned localLayers=layers-directionalLayers;
 if(std::max(localLayers,directionalLayers)>unsigned(std::max(0,m_capabilities.limits.arrayTextureLayers)))return false;
 GLint draw=0,read=0;
 glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&draw);
 glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING,&read);
 GLuint temporary=0;
 glGenFramebuffers(1,&temporary);
 glBindFramebuffer(GL_FRAMEBUFFER,temporary);
 const GLenum none=GL_NONE;
 glDrawBuffers(1,&none);glReadBuffer(GL_NONE);
 const auto allocate=[&](GLuint& texture,unsigned count,unsigned size,bool immutable) {
  if(!count)return true;
  glGenTextures(1,&texture);
  glBindTexture(GL_TEXTURE_2D_ARRAY,texture);
#if !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
  if(immutable)glTexStorage3D(GL_TEXTURE_2D_ARRAY,1,GL_DEPTH_COMPONENT24,size,size,count);
  else
#endif
   glTexImage3D(GL_TEXTURE_2D_ARRAY,0,GL_DEPTH_COMPONENT24,size,size,count,0,GL_DEPTH_COMPONENT,GL_UNSIGNED_INT,nullptr);
  glTexParameteri(GL_TEXTURE_2D_ARRAY,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D_ARRAY,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D_ARRAY,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D_ARRAY,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
  glFramebufferTextureLayer(GL_DRAW_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,texture,0,GLint(count-1));
  return glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE;
 };
 GLuint next=0,nextDirectional=0;
 const bool complete=allocate(next,localLayers,quality.shadowResolution,cubeViews)&&
                     allocate(nextDirectional,directionalLayers,quality.SunShadowResolution(),false);
 const auto attach=[&](GLenum target,unsigned slot){
  const bool sun=slot<directionalLayers;
  glFramebufferTextureLayer(target,GL_DEPTH_ATTACHMENT,sun?nextDirectional:next,0,
                            GLint(sun?slot:slot-directionalLayers));
 };
 if(complete&&preserve){
  for(unsigned i=0;i<m_shadowLayers;++i){
   const auto size=i<directionalLayers?quality.SunShadowResolution():quality.shadowResolution;
   glBindFramebuffer(GL_READ_FRAMEBUFFER,m_shadowFbo[i]);
   glReadBuffer(GL_NONE);
   attach(GL_DRAW_FRAMEBUFFER,i);
   glBlitFramebuffer(0,0,size,size,0,0,size,size,GL_DEPTH_BUFFER_BIT,GL_NEAREST);
  }
 }
 glDeleteFramebuffers(1,&temporary);
 if(!complete){
  glDeleteTextures(1,&next);glDeleteTextures(1,&nextDirectional);
  glBindFramebuffer(GL_DRAW_FRAMEBUFFER,GLuint(draw));glBindFramebuffer(GL_READ_FRAMEBUFFER,GLuint(read));
  return false;
 }
 for(unsigned i=0;i<layers;++i){
  if(!m_shadowFbo[i])glGenFramebuffers(1,&m_shadowFbo[i]);
  glBindFramebuffer(GL_FRAMEBUFFER,m_shadowFbo[i]);
  attach(GL_FRAMEBUFFER,i);
  glDrawBuffers(1,&none);glReadBuffer(GL_NONE);
 }
 if(m_pointShadowView){glDeleteTextures(1,&m_pointShadowView);m_pointShadowView=0;}
#if !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
 if(cubeViews&&layers>kLocalShadowBase){
  glGenTextures(1,&m_pointShadowView);
  glTextureView(m_pointShadowView,GL_TEXTURE_CUBE_MAP_ARRAY,next,GL_DEPTH_COMPONENT24,0,1,
                kLocalShadowBase-directionalLayers,layers-kLocalShadowBase);
  glBindTexture(GL_TEXTURE_CUBE_MAP_ARRAY,m_pointShadowView);
  glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
  glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
  glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY,GL_TEXTURE_WRAP_R,GL_CLAMP_TO_EDGE);
  glActiveTexture(GL_TEXTURE16);glBindTexture(GL_TEXTURE_CUBE_MAP_ARRAY,m_pointShadowView);glActiveTexture(GL_TEXTURE0);
 }
#endif
 for(unsigned i=layers;i<m_shadowLayers;++i){glDeleteFramebuffers(1,&m_shadowFbo[i]);m_shadowFbo[i]=0;}
 glDeleteTextures(1,&m_shadowArray);glDeleteTextures(1,&m_directionalShadowArray);
 m_shadowArray=next;m_directionalShadowArray=nextDirectional;m_shadowLayers=layers;
 if(SupportsIndependentShadowResolution()){
  GLint previous=0;glGetIntegerv(GL_CURRENT_PROGRAM,&previous);
  SetMeshGlobals([&](auto loc){
      glUniform1i(loc("uSeparateShadowMaps"),split);
  });
  glUseProgram(GLuint(previous));
 }
 glBindFramebuffer(GL_DRAW_FRAMEBUFFER,GLuint(draw));glBindFramebuffer(GL_READ_FRAMEBUFFER,GLuint(read));
 glBindTexture(GL_TEXTURE_2D_ARRAY,0);
 return true;
}

size_t Renderer::TextureResidentBytes(TextureHandle h) const {
    if (!ValidTexture(h))
        return 0;
    const auto &t = m_textures[h.id];
    size_t bytes = t.uploadedBytes;
    if (ValidTexture(t.colourView))
        bytes += m_textures[t.colourView.id].uploadedBytes;
    return bytes;
}
size_t Renderer::MeshResidentBytes(MeshHandle h) const {
    if (!h.IsValid() || h.id >= m_meshes.size() || !m_meshes[h.id].alive ||
        m_meshes[h.id].generation != h.generation)
        return 0;
    const auto &m = m_meshes[h.id];
    size_t bytes =
        size_t(m.vertexCount) * sizeof(MeshVertex) + size_t(m.indexCount) * 4 +
        (m.skinVbo ? size_t(m.vertexCount) * sizeof(MeshSkinVertex) : 0);
    for (auto handle : m.materials)
        if (ValidMaterial(handle))
            for (auto t : m_materials[handle.id].textures)
                bytes += TextureResidentBytes(t);
    return bytes;
}

TextureHandle Renderer::InstallTexture(GpuTexture texture) {
    TextureHandle handle;
    if (m_freeTextures.empty()) {
        handle.id = unsigned(m_textures.size());
        m_textures.push_back(std::move(texture));
    } else {
        handle.id = m_freeTextures.back();
        m_freeTextures.pop_back();
        texture.generation = m_textures[handle.id].generation;
        handle.generation = texture.generation;
        m_textures[handle.id] = std::move(texture);
    }
    return handle;
}
size_t Renderer::MaterialResidentBytes(MaterialHandle h) const {
    if (!ValidMaterial(h))
        return 0;
    size_t bytes = 0;
    for (auto t : m_materials[h.id].textures)
        bytes += TextureResidentBytes(t);
    return bytes;
}
size_t Renderer::EnvironmentResidentBytes(EnvironmentHandle h) const {
    return h.IsValid() && h.id < m_environments.size() &&
                   m_environments[h.id].alive
               ? m_environments[h.id].bytes
               : 0;
}

bool Renderer::ShadowMeshUsesCamera(MeshHandle handle) {
    const auto* mesh = GetMesh(handle);
    return !mesh || (mesh->lods.size() > 1 && mesh->lodPixels > 0 &&
                     !m_render->curved.count(handle.id));
}

bool Renderer::HasViewDependentMeshLods() const {
    if(m_reliefBytes)return true;
    // The multiplier is set per renderable. The previous object's choice is
    // not a world-wide policy and cannot qualify reuse for another camera.
    for (const auto& mesh : m_meshes)
        if (mesh.alive && mesh.lods.size() > 1 && mesh.lodPixels > 0 &&
            !m_render->curved.count(unsigned(&mesh-m_meshes.data())))
            return true;
    return false;
}

bool Renderer::ReuseShadowChart(int slot,const glm::mat4& matrix) {
    if(slot<0||slot>=kShadowMapCount||!m_shadowsEnabled||m_shadowPassActive||
       unsigned(slot)>=m_shadowLayers||!m_shadowContentValid[unsigned(slot)])return false;
    if(!m_render->viewUniforms.SetShadow(unsigned(slot),matrix))return false;
    m_shadowLightSpaceMatrix[slot]=matrix;
    ++m_stats.reusedShadowPasses;
    return true;
}

JudasRender::ShadowPassCache& Renderer::ShadowCache(){return m_render->shadowCache;}

void Renderer::SetDirectionalCascadeCount(unsigned n){
 SetMeshGlobals([&](auto loc){
     glUniform1i(loc("uSunCascadeCount"),GLint(std::min(n,3u)));
 });
}
