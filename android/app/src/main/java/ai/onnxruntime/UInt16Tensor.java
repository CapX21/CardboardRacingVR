package ai.onnxruntime;

import java.lang.reflect.Method;
import java.nio.Buffer;
import java.nio.ShortBuffer;

/**
 * Tensor uint16 sobre un búfer directo. ONNX Runtime lo admite, pero su API de Java (1.29) no lo expone: se usa el mismo
 * método nativo que OnnxTensor.createTensor. Está en este paquete porque los constructores no son públicos.
 */
public final class UInt16Tensor {
    private UInt16Tensor() {}

    public static OnnxTensor create(OrtEnvironment env, ShortBuffer data, long[] shape) throws OrtException {
        if (!data.isDirect()) throw new IllegalArgumentException("hace falta un búfer directo");
        TensorInfo.OnnxTensorType type = TensorInfo.OnnxTensorType.ONNX_TENSOR_ELEMENT_DATA_TYPE_UINT16;
        OrtAllocator allocator = env.defaultAllocator;
        try {
            Method create = OnnxTensor.class.getDeclaredMethod("createTensorFromBuffer",
                    long.class, long.class, Buffer.class, int.class, long.class, long[].class, int.class);
            create.setAccessible(true);
            long handle = (long) create.invoke(null, OnnxRuntime.ortApiHandle, allocator.handle, data, 0, 2L * data.capacity(), shape, type.value);
            return new OnnxTensor(handle, allocator.handle, new TensorInfo(shape, OnnxJavaType.INT16, type), data, false);
        } catch (ReflectiveOperationException e) {
            throw new IllegalStateException("esta versión de ONNX Runtime no es compatible", e);
        }
    }
}
