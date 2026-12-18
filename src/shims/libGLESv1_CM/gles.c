/*
 * libGLESv1_CM.so shim. Links the system libGL.so.1 (desktop GL, compat
 * profile), which already provides almost every GLES 1.x call the game uses.
 * Only the GLES-only float/fixed variants are implemented here.
 */
#define EXPORT __attribute__((visibility("default")))
typedef unsigned GLenum;
typedef int GLint, GLfixed;
typedef float GLfloat, GLclampf;
typedef double GLdouble;

#define GL_FOG_MODE 0x0B65

/* from libGL.so.1 */
void glOrtho(GLdouble l, GLdouble r, GLdouble b, GLdouble t, GLdouble n, GLdouble f);
void glDepthRange(GLdouble n, GLdouble f);
void glFogf(GLenum pname, GLfloat param);
void glFogi(GLenum pname, GLint param);

EXPORT void glOrthof(GLfloat l, GLfloat r, GLfloat b, GLfloat t, GLfloat n, GLfloat f)
{
    glOrtho(l, r, b, t, n, f);
}

EXPORT void glDepthRangef(GLclampf n, GLclampf f)
{
    glDepthRange(n, f);
}

EXPORT void glFogx(GLenum pname, GLfixed param)
{
    if (pname == GL_FOG_MODE)
        glFogi(pname, param); /* enum values are passed unconverted */
    else
        glFogf(pname, param / 65536.0f);
}
