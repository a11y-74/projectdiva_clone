"""Convert the shared shader sources to OpenGL ES 3.0."""
import re
def convert(source,vertex):
 metadata="\n".join("// "+line for line in source.splitlines() if re.search(r"layout\((?:std140,\s*)?binding\s*=",line) and "uniform" in line)

 source=re.sub(r"^#version[^\n]*","#version 300 es\nprecision highp float;\nprecision highp int;\nprecision highp sampler2D;\nprecision highp samplerCube;",source)
 source=re.sub(r"layout\(std430,\s*binding\s*=\s*0\)\s*readonly buffer Skinning","layout(std140) uniform Skinning",source)
 source=re.sub(r"layout\(std140,\s*binding\s*=\s*\d+\)","layout(std140)",source)
 source=re.sub(r"layout\(binding\s*=\s*\d+\)\s*","",source)
 varying = "out" if vertex else "in"
 mappings = re.findall(r"layout\(location\s*=\s*(\d+)\)\s*"+varying+r"\s+\w+\s+(\w+)",source)
 for location,name in mappings:
  source=re.sub(r"\b"+name+r"\b","mobileVarying"+location,source)
 source=re.sub(r"layout\(location\s*=\s*\d+\)\s*"+varying,varying,source)
 source=re.sub(r"textureQueryLod\(\s*\w+\s*,[^;]+?\)\.x","0.0",source)
 source=source.replace("in const","in")
 source=source.replace("precision highp samplerCube;","precision highp samplerCube;\n#define USE_VERTEX_ATTRIB 1\nint mobileBits(uint value,int offset,int count) { return int((value >> uint(offset)) & ((1u << uint(count))-1u)); }\n#define bitfieldExtract mobileBits\n")
 source=source.replace("in uint blend","in int blend")
 source=re.sub(r"layout\(std430,\s*binding\s*=\s*\d+\)\s*readonly buffer (\w+)",r"layout(std140) uniform \1",source)
 for macro in ["ALPHA_TEST_DEF"]:
  if re.search(r"#define\s+"+macro+r"\b",source): continue
  source=source.replace("precision highp samplerCube;","precision highp samplerCube;\n#ifndef "+macro+"\n#define "+macro+" 0\n#endif\n")
 if vertex:
  def attrib(m):
   loc,typ,name,count=m.groups();count=int(count)
   declarations="\n".join("layout(location = %d) in %s %s_%d;"%(int(loc)+i,typ,name,i) for i in range(count))
   return declarations+"\n#define "+name+" "+typ+"["+str(count)+"]("+",".join(name+"_"+str(i) for i in range(count))+")\n"
  source=re.sub(r"layout\(location\s*=\s*(\d+)\)\s*in\s+(\w+)\s+(\w+)\[(\d+)\];",attrib,source)
 source=re.sub(r"(?m)^([ \t]+)const\s+",r"\1",source)
 source=source.replace("in uint","in int").replace("for (uint ","for (int ").replace("uint idx = 0;","int idx = 0;")
 source=source.replace("i < 2.0","i < 2")
 source=source.replace("min(coc, 4)","min(coc, 4.0)")
 source=source.replace("uint i;","int i;").replace("mtxidx[1] < 0.0","mtxidx[1] < 0")
 source=source.replace("vec2 texture_size = textureSize(g_tile, 0);","vec2 texture_size = vec2(textureSize(g_tile, 0));")
 source=source.replace("min(radius_pixel, MAX_COC_RADIUS_PIXEL)","min(radius_pixel, float(MAX_COC_RADIUS_PIXEL))")
 source=source.replace("(SAMPLE_MAX_DIVISION - 1) * 0.5","float(SAMPLE_MAX_DIVISION - 1) * 0.5")
 source=source.replace("1.0 / SAMPLE_COUNT","1.0 / float(SAMPLE_COUNT)").replace("(-N * 0.5 + 0.5)","(-float(N) * 0.5 + 0.5)")
 if "textureGather(" in source:
  helper="vec4 mobileGather(sampler2D tex, vec2 uv) { ivec2 p=ivec2(floor(uv*vec2(textureSize(tex,0))-0.5)); ivec2 hi=textureSize(tex,0)-1; return vec4(texelFetch(tex,clamp(p+ivec2(0,1),ivec2(0),hi),0).r,texelFetch(tex,clamp(p+ivec2(1,1),ivec2(0),hi),0).r,texelFetch(tex,clamp(p+ivec2(1,0),ivec2(0),hi),0).r,texelFetch(tex,clamp(p,ivec2(0),hi),0).r); }\n"
  source=source.replace("precision highp samplerCube;","precision highp samplerCube;\n"+helper).replace("textureGather(","mobileGather(")
 return source+"\n"+metadata+"\n"
