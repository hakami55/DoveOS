import android.os.SystemClock;
import android.view.InputDevice;
import android.view.InputEvent;
import android.view.MotionEvent;
import java.lang.reflect.Method;

/** DoveDeX: one two-finger pinch on the phone's built-in display (id 0).
 * Used to shrink Android's simulated-display preview window ("Overlay #1"),
 * which supports pinch-to-resize. Args: start x0 y0 x1 y1, end x0 y0 x1 y1
 * in display-0 pixels. Runs as the shell user via app_process; writes no
 * settings and touches nothing but the given points. */
public final class PreviewShrink {
 private static Object manager;
 private static Method inject;

 public static void main(String[] args) throws Exception {
  if (args.length != 8) throw new IllegalArgumentException("Expected 8 coordinates");
  int[] v = new int[8];
  for (int i = 0; i < 8; i++) {
   if (!args[i].matches("[0-9]{1,4}")) throw new IllegalArgumentException("Bad coordinate");
   v[i] = Integer.parseInt(args[i]);
  }
  try {
   Class<?> g = Class.forName("android.hardware.input.InputManagerGlobal");
   manager = g.getMethod("getInstance").invoke(null);
   inject = g.getMethod("injectInputEvent", InputEvent.class, int.class);
  } catch (ReflectiveOperationException e) {
   Class<?> c = Class.forName("android.hardware.input.InputManager");
   manager = c.getMethod("getInstance").invoke(null);
   inject = c.getMethod("injectInputEvent", InputEvent.class, int.class);
  }
  MotionEvent.PointerProperties[] props = new MotionEvent.PointerProperties[2];
  MotionEvent.PointerCoords[] coords = new MotionEvent.PointerCoords[2];
  for (int i = 0; i < 2; i++) {
   props[i] = new MotionEvent.PointerProperties();
   props[i].id = i;
   props[i].toolType = MotionEvent.TOOL_TYPE_FINGER;
   coords[i] = new MotionEvent.PointerCoords();
   coords[i].pressure = 1f;
   coords[i].size = 1f;
  }
  long down = SystemClock.uptimeMillis();
  place(coords, v, 0f);
  send(down, MotionEvent.ACTION_DOWN, 1, props, coords);
  send(down, MotionEvent.ACTION_POINTER_DOWN | (1 << MotionEvent.ACTION_POINTER_INDEX_SHIFT), 2, props, coords);
  int steps = 14;
  for (int s = 1; s <= steps; s++) {
   Thread.sleep(16);
   place(coords, v, s / (float) steps);
   send(down, MotionEvent.ACTION_MOVE, 2, props, coords);
  }
  Thread.sleep(16);
  send(down, MotionEvent.ACTION_POINTER_UP | (1 << MotionEvent.ACTION_POINTER_INDEX_SHIFT), 2, props, coords);
  send(down, MotionEvent.ACTION_UP, 1, props, coords);
  System.out.println("PREVIEW_PINCH_SENT");
 }

 private static void place(MotionEvent.PointerCoords[] c, int[] v, float t) {
  c[0].x = v[0] + (v[4] - v[0]) * t; c[0].y = v[1] + (v[5] - v[1]) * t;
  c[1].x = v[2] + (v[6] - v[2]) * t; c[1].y = v[3] + (v[7] - v[3]) * t;
 }

 private static void send(long down, int action, int count, MotionEvent.PointerProperties[] p, MotionEvent.PointerCoords[] c) throws Exception {
  MotionEvent e = MotionEvent.obtain(down, SystemClock.uptimeMillis(), action, count, p, c, 0, 0, 1f, 1f, 0, 0, InputDevice.SOURCE_TOUCHSCREEN, 0);
  try { MotionEvent.class.getMethod("setDisplayId", int.class).invoke(e, 0); } catch (ReflectiveOperationException ignored) { }
  Object ok = inject.invoke(manager, e, 2);
  e.recycle();
  if (!Boolean.TRUE.equals(ok)) throw new IllegalStateException("Input injection refused, action=" + action);
 }
}
