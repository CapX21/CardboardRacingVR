package com.cardboardracing.vr.render

import android.opengl.EGL14
import android.opengl.EGLConfig
import android.opengl.EGLContext
import android.opengl.EGLDisplay

/** Lo que el visor dibuja detrás de la pantalla en realidad aumentada: [ArCamera] o [WideCamera]. */
interface ArBackground {
    val latest: ArCamera.Snapshot?
    /** Hilo GL del visor: empieza a recoger imágenes con un contexto que comparte texturas con [shared]. */
    fun startGl(display: EGLDisplay, config: EGLConfig, shared: EGLContext, textures: IntArray)
    fun stopGl()
}

/** Ejecuta [body] en este hilo con un contexto GL que comparte texturas con [shared]. Devuelve false si no se puede crear. */
internal inline fun withSharedContext(display: EGLDisplay, config: EGLConfig, shared: EGLContext, body: () -> Unit): Boolean {
    val ctx = EGL14.eglCreateContext(display, config, shared, intArrayOf(EGL14.EGL_CONTEXT_CLIENT_VERSION, 2, EGL14.EGL_NONE), 0)
    // Sin superficie (EGL_KHR_surfaceless_context, disponible en Android); si no, un pbuffer de 1×1.
    var surf = EGL14.EGL_NO_SURFACE
    if (!EGL14.eglMakeCurrent(display, surf, surf, ctx)) {
        surf = EGL14.eglCreatePbufferSurface(display, config, intArrayOf(EGL14.EGL_WIDTH, 1, EGL14.EGL_HEIGHT, 1, EGL14.EGL_NONE), 0)
        if (!EGL14.eglMakeCurrent(display, surf, surf, ctx)) {
            EGL14.eglDestroyContext(display, ctx)
            return false
        }
    }
    body()
    EGL14.eglMakeCurrent(display, EGL14.EGL_NO_SURFACE, EGL14.EGL_NO_SURFACE, EGL14.EGL_NO_CONTEXT)
    if (surf != EGL14.EGL_NO_SURFACE) EGL14.eglDestroySurface(display, surf)
    EGL14.eglDestroyContext(display, ctx)
    return true
}
