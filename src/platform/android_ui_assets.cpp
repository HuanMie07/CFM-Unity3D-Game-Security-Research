#include "cfm/ui.hpp"
#include <GLES3/gl3.h>
#include "stb_image.h"
#include "assets/huanmie_logo.h"

namespace cfm {
TextureInfo LoadBrandTexture(){
    TextureInfo texture;int channels=0;
    unsigned char* pixels=stbi_load_from_memory(huanmie_logo_data,sizeof(huanmie_logo_data),
                                               &texture.w,&texture.h,&channels,4);
    if(!pixels)return {};
    GLint previous=0,alignment=0;glGetIntegerv(GL_TEXTURE_BINDING_2D,&previous);
    glGetIntegerv(GL_UNPACK_ALIGNMENT,&alignment);
    GLuint id=0;glGenTextures(1,&id);glBindTexture(GL_TEXTURE_2D,id);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    glPixelStorei(GL_UNPACK_ALIGNMENT,1);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,texture.w,texture.h,0,GL_RGBA,GL_UNSIGNED_BYTE,pixels);
    stbi_image_free(pixels);
    glPixelStorei(GL_UNPACK_ALIGNMENT,alignment);glBindTexture(GL_TEXTURE_2D,previous);
    texture.DS=id;return texture;
}
void DestroyBrandTexture(TextureInfo& texture){
    const GLuint id=static_cast<GLuint>(texture.DS);if(id)glDeleteTextures(1,&id);texture={};
}
} // namespace cfm
