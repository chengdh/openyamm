package org.openyamm.android;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.view.View;
import android.view.ViewGroup;

/**
 * The pointer and the focus ring a gamepad drives over the SDL surface.
 *
 * Android only paints a cursor for a real mouse: SDL's Android backend forwards ShowCursor to a
 * PointerIcon (src/video/android/SDL_androidmouse.c), which the system draws on hover events. A
 * gamepad produces no hover, so the emulated pointer the engine moves with SDL_WarpMouseInWindow
 * stays invisible. This view paints it instead.
 *
 * The gamepad also walks the controls a screen reports (game/app/GamepadInput, game/ui/GameplayUiFocus).
 * Many panels draw no hover art of their own - a bare button in a hand-drawn frame does not change -
 * so the focused control is ringed here: the highlight is the same on every screen, whatever the
 * screen's own art does.
 *
 * The engine thread calls {@link #update} every frame in cursor mode; nothing here is touched from
 * that thread beyond volatile fields.
 */
final class GamepadCursorView extends View {
    private static final float ArrowHeightDp = 26.0f;

    // The arrow is drawn in these units and scaled to ArrowHeightDp.
    private static final float ArrowWidthUnits = 11.0f;
    private static final float ArrowHeightUnits = 20.0f;

    private static final float FocusRingDp = 2.0f;
    private static final float FocusCornerDp = 3.0f;

    private final Paint outlinePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint fillPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint focusPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint focusShadowPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Path arrow = new Path();
    private final RectF focusRect = new RectF();
    private final float unit;
    private final float density;
    private final int arrowWidth;
    private final int arrowHeight;

    private volatile float stateX;
    private volatile float stateY;
    private volatile float stateRenderWidth;
    private volatile float stateRenderHeight;
    private volatile boolean stateVisible;
    private volatile float stateFocusX;
    private volatile float stateFocusY;
    private volatile float stateFocusWidth;
    private volatile float stateFocusHeight;
    private volatile boolean stateFocusVisible;

    GamepadCursorView(Context context) {
        super(context);

        density = getResources().getDisplayMetrics().density;
        unit = ArrowHeightDp * density / ArrowHeightUnits;

        float stroke = Math.max(2.0f, unit * 1.4f);
        outlinePaint.setStyle(Paint.Style.STROKE);
        outlinePaint.setStrokeWidth(stroke);
        outlinePaint.setStrokeJoin(Paint.Join.ROUND);
        outlinePaint.setColor(Color.rgb(16, 16, 16));
        fillPaint.setStyle(Paint.Style.FILL);
        fillPaint.setColor(Color.rgb(246, 243, 233));

        // A pale ring, dark enough at its edge to read on parchment and on stone alike.
        focusShadowPaint.setStyle(Paint.Style.STROKE);
        focusShadowPaint.setStrokeWidth(FocusRingDp * density + 2.0f);
        focusShadowPaint.setColor(Color.argb(150, 0, 0, 0));
        focusPaint.setStyle(Paint.Style.STROKE);
        focusPaint.setStrokeWidth(FocusRingDp * density);
        focusPaint.setColor(Color.rgb(255, 238, 170));

        arrow.moveTo(0.0f, 0.0f);
        arrow.lineTo(0.0f, 16.0f * unit);
        arrow.lineTo(4.0f * unit, 12.5f * unit);
        arrow.lineTo(6.5f * unit, 18.5f * unit);
        arrow.lineTo(9.0f * unit, 17.5f * unit);
        arrow.lineTo(6.5f * unit, 11.5f * unit);
        arrow.lineTo(11.0f * unit, 11.5f * unit);
        arrow.close();

        arrowWidth = (int)Math.ceil(ArrowWidthUnits * unit + stroke * 2.0f);
        arrowHeight = (int)Math.ceil(ArrowHeightUnits * unit + stroke * 2.0f);

        setVisibility(GONE);
        setClickable(false);
        setFocusable(false);
        setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO);
    }

    @Override
    protected void onMeasure(int widthMeasureSpec, int heightMeasureSpec) {
        // The view fills its parent: the ring is drawn wherever the focused control is, in render
        // pixels scaled to the layout, so the canvas has to cover the whole surface.
        setMeasuredDimension(Math.max(MeasureSpec.getSize(widthMeasureSpec), 0),
                             Math.max(MeasureSpec.getSize(heightMeasureSpec), 0));
    }

    /** Called from the engine thread: pointer in render pixels, focus rect in render pixels. */
    void update(float x, float y, float renderWidth, float renderHeight, boolean visible,
                float focusX, float focusY, float focusWidth, float focusHeight,
                boolean focusVisible) {
        stateX = x;
        stateY = y;
        stateRenderWidth = renderWidth;
        stateRenderHeight = renderHeight;
        stateVisible = visible;
        stateFocusX = focusX;
        stateFocusY = focusY;
        stateFocusWidth = focusWidth;
        stateFocusHeight = focusHeight;
        stateFocusVisible = focusVisible;

        post(this::apply);
    }

    private void apply() {
        boolean shown = stateVisible;

        if (getVisibility() != (shown ? VISIBLE : GONE)) {
            setVisibility(shown ? VISIBLE : GONE);
        }

        if (shown) {
            invalidate();
        }
    }

    @Override
    protected void onDraw(Canvas canvas) {
        float renderWidth = stateRenderWidth;
        float renderHeight = stateRenderHeight;

        if (renderWidth <= 0.0f || renderHeight <= 0.0f) {
            return;
        }

        float scaleX = getWidth() / renderWidth;
        float scaleY = getHeight() / renderHeight;

        if (stateFocusVisible && stateFocusWidth > 0.0f && stateFocusHeight > 0.0f) {
            // The ring hugs the control it marks: the stroke is drawn inside the control's own rectangle, so the
            // outline is the size of the thing chosen and not a frame floating around it.
            float inset = focusPaint.getStrokeWidth() * 0.5f;
            focusRect.set(stateFocusX * scaleX + inset, stateFocusY * scaleY + inset,
                          (stateFocusX + stateFocusWidth) * scaleX - inset,
                          (stateFocusY + stateFocusHeight) * scaleY - inset);

            if (focusRect.width() <= inset * 2.0f || focusRect.height() <= inset * 2.0f) {
                focusRect.set(stateFocusX * scaleX, stateFocusY * scaleY,
                              (stateFocusX + stateFocusWidth) * scaleX,
                              (stateFocusY + stateFocusHeight) * scaleY);
            }

            float radius = FocusCornerDp * density;
            canvas.drawRoundRect(focusRect, radius, radius, focusShadowPaint);
            canvas.drawRoundRect(focusRect, radius, radius, focusPaint);
            return;
        }

        if (!stateVisible) {
            return;
        }

        // Free aim: the arrow, positioned at the pointer the engine moves.
        canvas.save();
        canvas.translate(stateX * scaleX, stateY * scaleY);
        canvas.translate(outlinePaint.getStrokeWidth(), outlinePaint.getStrokeWidth());
        canvas.drawPath(arrow, outlinePaint);
        canvas.drawPath(arrow, fillPaint);
        canvas.restore();
    }
}
