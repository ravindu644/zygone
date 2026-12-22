// Copyright (C) 2026 ravindu644 <droidcasts@protonmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
package zygone;

import android.os.IBinder;
import android.os.Parcel;

/**
 * Tells the power HAL that a finger is on the panel, as Android does for its own touches
 * (InputDispatcher pokes PowerManagerService, which calls setBoost(INTERACTION)). Zygone holds the
 * touchscreen, so Android sends none. Many vendors raise the CPU's and the GPU's clocks for it.
 */
final class Power {
    private static final String NAME = "android.hardware.power.IPower";
    private static final int SET_BOOST = 3, IS_BOOST_SUPPORTED = 4; // the order in IPower.aidl
    private static final int INTERACTION = 0;
    private static IBinder hal;
    private static boolean asked;

    static void interaction() {
        try {
            if (!asked) {
                asked = true;
                hal = supported();
                System.err.println(hal == null ? "no touch boost: the power HAL has none" : "touch boost");
            }
            if (hal == null)
                return;
            Parcel data = Parcel.obtain();
            data.writeInterfaceToken(NAME);
            data.writeInt(INTERACTION);
            data.writeInt(0); // its duration: the vendor's own
            hal.transact(SET_BOOST, data, null, IBinder.FLAG_ONEWAY);
            data.recycle();
        } catch (Exception e) {
            hal = null; // and the visit goes on without it
            System.err.println("no touch boost: " + e);
        }
    }

    private static final String VRR = "com.oplus.vrr.IOPlusRefreshRate";
    private static final int SET_EXTERNAL_REFRESH_RATE_STATUS = 1;
    private static boolean held, noVrr;

    /**
     * ColorOS lowers the panel's refresh rate when Android sees no touches (its TouchIdle vote, 50 Hz on a
     * OnePlus Pad), and Zygone holds the touchscreen. Oplus's vrr service switches that vote off, as Anland
     * does it (OplusRefreshRateLease, commit 796b20a): a setFrameRate() vote does not help there. The switch
     * is the whole phone's, so it is given back whenever the panel is Android's again. Nothing on other phones.
     */
    static synchronized void holdRefreshRate(boolean hold) {
        if (hold == held || noVrr)
            return;
        Parcel data = Parcel.obtain(), reply = Parcel.obtain();
        try {
            IBinder vrr = (IBinder) Class.forName("android.os.ServiceManager")
                    .getMethod("checkService", String.class).invoke(null, "oplus_vrr_service");
            if (vrr == null) {
                noVrr = true; // not an Oplus phone, or Android's UI is gone
                return;
            }
            data.writeInterfaceToken(VRR);
            data.writeInt(hold ? 1 : 0);
            vrr.transact(SET_EXTERNAL_REFRESH_RATE_STATUS, data, reply, 0);
            reply.readException();
            held = hold;
            System.err.println(hold ? "ColorOS's refresh rate held up" : "ColorOS's refresh rate given back");
        } catch (Exception e) {
            // Tried again next time; zygone gives it back after this process in any case.
            System.err.println("ColorOS's refresh rate " + (hold ? "not held: " : "not given back: ") + e);
        } finally {
            data.recycle();
            reply.recycle();
        }
    }

    private static IBinder supported() throws Exception {
        IBinder power = (IBinder) Class.forName("android.os.ServiceManager")
                .getMethod("getService", String.class).invoke(null, NAME + "/default");
        if (power == null)
            return null;
        Parcel data = Parcel.obtain(), reply = Parcel.obtain();
        data.writeInterfaceToken(NAME);
        data.writeInt(INTERACTION);
        power.transact(IS_BOOST_SUPPORTED, data, reply, 0);
        reply.readException();
        boolean yes = reply.readInt() != 0;
        data.recycle();
        reply.recycle();
        return yes ? power : null;
    }
}
