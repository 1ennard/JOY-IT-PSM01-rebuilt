"""PSM01 Control & Flash - desktop GUI for the Joy-IT JT-PSM01.

Works with the stock firmware and with PSM01-rebuilt.  Pure Tkinter +
pyserial, runs on Windows, macOS and Linux.

    python -m psm01            (or: psm01-gui)
"""
from __future__ import annotations

import csv
import os
import queue
import threading
import time
import tkinter as tk
from collections import deque
from tkinter import filedialog, messagebox, ttk

from . import flasher, protocol as P
from .device import PSM01, PSM01Error, find_ports
from .protocol import Item
from .simulator import SimulatedPSM01

DEMO_PORT = 'Demo (simulated PSM01)'
APP_TITLE = 'PSM01 Control & Flash'
COL_V, COL_I, COL_P = '#f5c518', '#40c8ff', '#f078ff'
BG_DARK = '#16191f'


class Plot(tk.Canvas):
    """Minimal strip chart for V and I (two independent y axes)."""

    def __init__(self, master, **kw):
        super().__init__(master, bg=BG_DARK, highlightthickness=0, **kw)
        self.window = 60.0
        self.data = deque(maxlen=20000)       # (t, v, i)
        self.bind('<Configure>', lambda e: self.redraw())

    def add(self, t, v, i):
        self.data.append((t, v, i))

    def clear(self):
        self.data.clear()
        self.redraw()

    def redraw(self):
        self.delete('all')
        w, h = self.winfo_width(), self.winfo_height()
        if w < 50 or h < 50:
            return
        l, r, t, b = 46, 46, 12, 24
        pw, ph = w - l - r, h - t - b
        for k in range(5):
            y = t + ph * k / 4
            self.create_line(l, y, l + pw, y, fill='#2a2f38')
        self.create_rectangle(l, t, l + pw, t + ph, outline='#3a404c')
        if not self.data:
            self.create_text(w / 2, h / 2, text='no data', fill='#666')
            return
        now = self.data[-1][0]
        pts = [d for d in self.data if d[0] >= now - self.window]
        vmax = max(1.0, max(d[1] for d in pts) * 1.15)
        imax = max(0.1, max(d[2] for d in pts) * 1.15)
        for k in range(5):
            y = t + ph * k / 4
            self.create_text(l - 4, y, text='%.1f' % (vmax * (1 - k / 4)), anchor='e', fill=COL_V, font=('TkDefaultFont', 8))
            self.create_text(l + pw + 4, y, text='%.2f' % (imax * (1 - k / 4)), anchor='w', fill=COL_I, font=('TkDefaultFont', 8))
        self.create_text(l, h - 10, text='-%ds' % self.window, anchor='w', fill='#888', font=('TkDefaultFont', 8))
        self.create_text(l + pw, h - 10, text='now', anchor='e', fill='#888', font=('TkDefaultFont', 8))
        self.create_text(l + 4, t + 2, text='V', anchor='nw', fill=COL_V)
        self.create_text(l + pw - 4, t + 2, text='A', anchor='ne', fill=COL_I)
        xs = lambda tt: l + pw * (1 - (now - tt) / self.window)
        for idx, top, col, width in ((1, vmax, COL_V, 4), (2, imax, COL_I, 1.5)):
            line = []
            for d in pts:
                line += [xs(d[0]), t + ph * (1 - d[idx] / top)]
            if len(line) >= 4:
                self.create_line(*line, fill=col, width=width)


class App(tk.Tk):
    def __init__(self):
        super().__init__()
        self.title(APP_TITLE)
        self.geometry('1120x720')
        self.minsize(980, 640)
        self.dev: PSM01 | None = None
        self.sim: SimulatedPSM01 | None = None
        self.events: 'queue.Queue[tuple]' = queue.Queue()
        self.recording = None
        self.auto_thread = None
        self.auto_stop = threading.Event()
        self.flash_thread = None
        self._style()
        self._build()
        self.refresh_ports()
        self.after(100, self._tick)
        self.protocol('WM_DELETE_WINDOW', self.on_close)

    # ------------------------------------------------------------- layout
    def _style(self):
        s = ttk.Style(self)
        try:
            s.theme_use('clam')
        except tk.TclError:
            pass
        s.configure('Big.TLabel', font=('TkFixedFont', 34, 'bold'), background=BG_DARK)
        s.configure('Dark.TFrame', background=BG_DARK)
        s.configure('Info.TLabel', background=BG_DARK, foreground='#d0d4dc', font=('TkDefaultFont', 11))
        s.configure('On.TButton', font=('TkDefaultFont', 14, 'bold'), foreground='white', background='#1f9d55')
        s.map('On.TButton', background=[('active', '#24b865')])
        s.configure('Off.TButton', font=('TkDefaultFont', 14, 'bold'), foreground='#ddd', background='#444a55')
        s.map('Off.TButton', background=[('active', '#555c69')])
        s.configure('Hdr.TLabel', font=('TkDefaultFont', 10, 'bold'))

    def _build(self):
        top = ttk.Frame(self, padding=(8, 6))
        top.pack(fill='x')
        ttk.Label(top, text='Port').pack(side='left')
        self.port_var = tk.StringVar()
        self.port_cb = ttk.Combobox(top, textvariable=self.port_var, width=38, state='readonly')
        self.port_cb.pack(side='left', padx=4)
        ttk.Button(top, text='Refresh', command=self.refresh_ports).pack(side='left')
        self.conn_btn = ttk.Button(top, text='Connect', command=self.toggle_connect)
        self.conn_btn.pack(side='left', padx=6)
        self.status_var = tk.StringVar(value='not connected')
        ttk.Label(top, textvariable=self.status_var).pack(side='left', padx=10)

        nb = ttk.Notebook(self)
        nb.pack(fill='both', expand=True, padx=8, pady=(0, 8))
        self.nb = nb
        self._build_control(nb)
        self._build_settings(nb)
        self._build_auto(nb)
        self._build_firmware(nb)
        self._build_log(nb)

    def _build_control(self, nb):
        f = ttk.Frame(nb, padding=8)
        nb.add(f, text='Control')
        f.columnconfigure(2, weight=1)
        f.rowconfigure(1, weight=1)

        rd = ttk.Frame(f, style='Dark.TFrame', padding=12)
        rd.grid(row=0, column=0, rowspan=2, sticky='ns')
        self.v_lbl = ttk.Label(rd, text='--.--- V', style='Big.TLabel', foreground=COL_V)
        self.i_lbl = ttk.Label(rd, text='-.---- A', style='Big.TLabel', foreground=COL_I)
        self.p_lbl = ttk.Label(rd, text='---.-- W', style='Big.TLabel', foreground=COL_P)
        for w in (self.v_lbl, self.i_lbl, self.p_lbl):
            w.pack(anchor='e')
        self.info_var = tk.StringVar(value='')
        ttk.Label(rd, textvariable=self.info_var, style='Info.TLabel', justify='left').pack(anchor='w', pady=(12, 0))
        self.meter_var = tk.StringVar(value='')
        ttk.Label(rd, textvariable=self.meter_var, style='Info.TLabel').pack(anchor='w', pady=(6, 0))

        sp = ttk.LabelFrame(f, text='Set-points', padding=8)
        sp.grid(row=0, column=1, sticky='new', padx=8)
        self.vset_var = tk.DoubleVar(value=5.0)
        self.iset_var = tk.DoubleVar(value=1.0)
        ttk.Label(sp, text='Voltage [V]').grid(row=0, column=0, sticky='w')
        ttk.Spinbox(sp, from_=0, to=30, increment=0.01, textvariable=self.vset_var, width=8, format='%.2f').grid(row=0, column=1)
        ttk.Button(sp, text='Set', width=5, command=lambda: self._do(self.dev.set_voltage, self.vset_var.get())).grid(row=0, column=2, padx=4)
        ttk.Label(sp, text='Current [A]').grid(row=1, column=0, sticky='w')
        ttk.Spinbox(sp, from_=0, to=5.1, increment=0.001, textvariable=self.iset_var, width=8, format='%.3f').grid(row=1, column=1)
        ttk.Button(sp, text='Set', width=5, command=lambda: self._do(self.dev.set_current, self.iset_var.get())).grid(row=1, column=2, padx=4)
        self.lim_var = tk.StringVar(value='')
        ttk.Label(sp, textvariable=self.lim_var, foreground='#777').grid(row=2, column=0, columnspan=3, sticky='w', pady=(4, 0))
        self.out_btn = ttk.Button(sp, text='OUTPUT OFF', style='Off.TButton', command=self.toggle_output)
        self.out_btn.grid(row=3, column=0, columnspan=3, sticky='ew', pady=(10, 0), ipady=8)

        pr = ttk.LabelFrame(f, text='Presets (data groups)', padding=8)
        pr.grid(row=1, column=1, sticky='new', padx=8, pady=(8, 0))
        self.preset_vars = []
        for g in range(6):
            vv, iv = tk.DoubleVar(value=0.0), tk.DoubleVar(value=0.0)
            self.preset_vars.append((vv, iv))
            ttk.Label(pr, text='M%d' % (g + 1)).grid(row=g, column=0)
            ttk.Entry(pr, textvariable=vv, width=7).grid(row=g, column=1)
            ttk.Label(pr, text='V').grid(row=g, column=2)
            ttk.Entry(pr, textvariable=iv, width=7).grid(row=g, column=3)
            ttk.Label(pr, text='A').grid(row=g, column=4)
            ttk.Button(pr, text='Store', width=6, command=lambda g=g: self.store_preset(g + 1)).grid(row=g, column=5, padx=2)
            ttk.Button(pr, text='Recall', width=6, command=lambda g=g: self.recall_preset(g + 1)).grid(row=g, column=6)

        pl = ttk.LabelFrame(f, text='Live plot', padding=4)
        pl.grid(row=0, column=2, rowspan=2, sticky='nsew')
        pl.rowconfigure(0, weight=1)
        pl.columnconfigure(0, weight=1)
        self.plot = Plot(pl, width=420, height=360)
        self.plot.grid(row=0, column=0, columnspan=4, sticky='nsew')
        ttk.Label(pl, text='Window [s]').grid(row=1, column=0, sticky='e')
        self.win_var = tk.IntVar(value=60)
        ttk.Combobox(pl, textvariable=self.win_var, values=(10, 30, 60, 300, 900), width=5, state='readonly').grid(row=1, column=1, sticky='w')
        self.rec_btn = ttk.Button(pl, text='Record CSV...', command=self.toggle_record)
        self.rec_btn.grid(row=1, column=2, sticky='e', pady=4)
        ttk.Button(pl, text='Clear', command=self.plot.clear).grid(row=1, column=3, sticky='e', padx=4)

    def _build_settings(self, nb):
        f = ttk.Frame(nb, padding=12)
        nb.add(f, text='Protection & Settings')
        prot = ttk.LabelFrame(f, text='Protection limits', padding=10)
        prot.grid(row=0, column=0, sticky='nw')
        self.prot_vars = {}
        rows = [('Over-voltage OVP [V]', Item.OVP, 0, 31), ('Over-current OCP [A]', Item.OCP, 0, 5.1),
                ('Over-power OPP [W]', Item.OPP, 0, 150), ('Over-temperature OTP [°C]', Item.OTP, 0, 99),
                ('Input under-voltage LVP [V]', Item.LVP, 5, 30)]
        for r, (txt, item, lo, hi) in enumerate(rows):
            v = tk.DoubleVar(value=0)
            self.prot_vars[item] = v
            ttk.Label(prot, text=txt).grid(row=r, column=0, sticky='w', pady=2)
            ttk.Spinbox(prot, from_=lo, to=hi, increment=0.1, textvariable=v, width=8).grid(row=r, column=1, padx=6)
            ttk.Button(prot, text='Apply', command=lambda i=item, v=v: self._do(self.dev.write, i, v.get())).grid(row=r, column=2)

        sysf = ttk.LabelFrame(f, text='Device', padding=10)
        sysf.grid(row=0, column=1, sticky='nw', padx=12)
        self.bright_var = tk.IntVar(value=10)
        self.vol_var = tk.IntVar(value=10)
        self.meter_on = tk.BooleanVar(value=True)
        ttk.Label(sysf, text='Display brightness').grid(row=0, column=0, sticky='w')
        ttk.Scale(sysf, from_=1, to=14, variable=self.bright_var, orient='horizontal', length=160,
                  command=lambda e: None).grid(row=0, column=1)
        ttk.Button(sysf, text='Apply', command=lambda: self._do(self.dev.set_brightness, self.bright_var.get())).grid(row=0, column=2, padx=4)
        ttk.Label(sysf, text='Buzzer volume (0 = mute)').grid(row=1, column=0, sticky='w')
        ttk.Scale(sysf, from_=0, to=14, variable=self.vol_var, orient='horizontal', length=160).grid(row=1, column=1)
        ttk.Button(sysf, text='Apply', command=lambda: self._do(self.dev.set_volume, self.vol_var.get())).grid(row=1, column=2, padx=4)
        ttk.Checkbutton(sysf, text='Energy metering (Ah / Wh)', variable=self.meter_on,
                        command=lambda: self._do(self.dev.set_metering, self.meter_on.get())).grid(row=2, column=0, columnspan=2, sticky='w', pady=6)
        ttk.Button(sysf, text='Reset meter', command=self.reset_meter).grid(row=2, column=2)
        ttk.Button(f, text='Read everything from device', command=lambda: self._do(self.sync_from_device)).grid(row=1, column=0, sticky='w', pady=12)
        self.devinfo_var = tk.StringVar(value='')
        ttk.Label(f, textvariable=self.devinfo_var, justify='left').grid(row=2, column=0, columnspan=2, sticky='w')

    def _build_auto(self, nb):
        f = ttk.Frame(nb, padding=12)
        nb.add(f, text='Automation')
        sw = ttk.LabelFrame(f, text='Sweep', padding=10)
        sw.grid(row=0, column=0, sticky='nw')
        self.sw_kind = tk.StringVar(value='voltage')
        ttk.Radiobutton(sw, text='Voltage sweep (fixed current limit)', variable=self.sw_kind, value='voltage').grid(row=0, column=0, columnspan=2, sticky='w')
        ttk.Radiobutton(sw, text='Current sweep (fixed voltage)', variable=self.sw_kind, value='current').grid(row=1, column=0, columnspan=2, sticky='w')
        self.sw_vars = {}
        for r, (k, txt, d) in enumerate((('start', 'Start', 1.0), ('stop', 'Stop', 5.0), ('step', 'Step', 0.5),
                                          ('fixed', 'Fixed I / V', 1.0), ('dwell', 'Dwell [s]', 1.0)), start=2):
            v = tk.DoubleVar(value=d)
            self.sw_vars[k] = v
            ttk.Label(sw, text=txt).grid(row=r, column=0, sticky='w')
            ttk.Entry(sw, textvariable=v, width=8).grid(row=r, column=1, sticky='w', pady=1)
        ttk.Button(sw, text='Run sweep', command=self.run_sweep).grid(row=7, column=0, pady=(8, 0), sticky='w')

        sq = ttk.LabelFrame(f, text='Sequence', padding=10)
        sq.grid(row=0, column=1, sticky='nw', padx=12)
        self.seq_rows = []
        ttk.Label(sq, text='#').grid(row=0, column=0)
        ttk.Label(sq, text='V').grid(row=0, column=1)
        ttk.Label(sq, text='A').grid(row=0, column=2)
        ttk.Label(sq, text='Dwell s').grid(row=0, column=3)
        for r in range(10):
            vs = (tk.StringVar(value='%.1f' % (r + 1) if r < 5 else ''), tk.StringVar(value='1.0' if r < 5 else ''),
                  tk.StringVar(value='1.0' if r < 5 else ''))
            self.seq_rows.append(vs)
            ttk.Label(sq, text=str(r + 1)).grid(row=r + 1, column=0)
            for c, v in enumerate(vs):
                ttk.Entry(sq, textvariable=v, width=7).grid(row=r + 1, column=c + 1, padx=1)
        self.seq_loops = tk.IntVar(value=1)
        ttk.Label(sq, text='Repeat').grid(row=11, column=0, columnspan=2, sticky='e')
        ttk.Spinbox(sq, from_=1, to=10000, textvariable=self.seq_loops, width=6).grid(row=11, column=2)
        ttk.Button(sq, text='Run sequence', command=self.run_sequence).grid(row=12, column=0, columnspan=3, pady=(8, 0), sticky='w')

        ctl = ttk.Frame(f)
        ctl.grid(row=1, column=0, columnspan=2, sticky='w', pady=12)
        ttk.Button(ctl, text='STOP automation', command=self.stop_auto).pack(side='left')
        self.auto_var = tk.StringVar(value='idle')
        ttk.Label(ctl, textvariable=self.auto_var).pack(side='left', padx=10)
        ttk.Label(f, text='The output is switched on at the start and off at the end of a run.\n'
                          'Values are clamped to the device limits.', foreground='#777').grid(row=2, column=0, columnspan=2, sticky='w')

    def _build_firmware(self, nb):
        f = ttk.Frame(nb, padding=12)
        nb.add(f, text='Firmware')
        f.columnconfigure(1, weight=1)
        ttk.Label(f, text='Firmware image (.bin)').grid(row=0, column=0, sticky='w')
        self.fw_path = tk.StringVar()
        ttk.Entry(f, textvariable=self.fw_path).grid(row=0, column=1, sticky='ew', padx=6)
        ttk.Button(f, text='Browse...', command=self.pick_firmware).grid(row=0, column=2)
        self.fw_info = tk.StringVar(value='select a firmware image')
        ttk.Label(f, textvariable=self.fw_info, justify='left').grid(row=1, column=0, columnspan=3, sticky='w', pady=6)
        btns = ttk.Frame(f)
        btns.grid(row=2, column=0, columnspan=3, sticky='w')
        ttk.Button(btns, text='Flash firmware', command=self.flash_auto).pack(side='left')
        ttk.Button(btns, text='Flash to drive...', command=self.flash_manual).pack(side='left', padx=6)
        ttk.Button(btns, text='Restart device into bootloader', command=self.boot_only).pack(side='left')
        ttk.Label(f, justify='left', foreground='#555', text=(
            'How it works: the PSM01 keeps Joy-IT\'s USB bootloader.  "Flash firmware" sends the BOOT command,\n'
            'waits for the bootloader drive to appear, copies the image onto it and waits for the restart.\n'
            'Without a working firmware: hold the HOME button while plugging in the micro-USB cable, then use\n'
            '"Flash to drive..." and pick the drive.  The stock firmware (APP_JT-PSM01_V1.0.1_*.bin from\n'
            'joy-it.net) can be restored the same way.  Only raw .bin images linked for 0x08007800 are accepted.'
        )).grid(row=3, column=0, columnspan=3, sticky='w', pady=10)
        self.fw_log = tk.Text(f, height=14, state='disabled', bg='#101318', fg='#cfd3da', font=('TkFixedFont', 9))
        self.fw_log.grid(row=4, column=0, columnspan=3, sticky='nsew')
        f.rowconfigure(4, weight=1)

    def _build_log(self, nb):
        f = ttk.Frame(nb, padding=6)
        nb.add(f, text='Log')
        self.log_txt = tk.Text(f, state='disabled', bg='#101318', fg='#cfd3da', font=('TkFixedFont', 9))
        self.log_txt.pack(fill='both', expand=True)

    # ------------------------------------------------------------- helpers
    def log(self, msg, widget=None):
        widget = widget or self.log_txt
        widget.configure(state='normal')
        widget.insert('end', time.strftime('%H:%M:%S ') + msg + '\n')
        widget.see('end')
        widget.configure(state='disabled')

    def _do(self, fn, *args):
        if not self.dev or not self.dev.connected:
            messagebox.showwarning(APP_TITLE, 'Not connected')
            return
        try:
            fn(*args)
        except Exception as e:                       # noqa: BLE001
            self.log('error: %s' % e)
            messagebox.showerror(APP_TITLE, str(e))

    def refresh_ports(self):
        ports = find_ports()
        values = ['%s  %s%s' % (d, desc, '  [PSM01]' if hit else '') for d, desc, hit in ports] + [DEMO_PORT]
        self.port_cb['values'] = values
        if values and not self.port_var.get():
            self.port_var.set(values[0])

    # ------------------------------------------------------------- connection
    def toggle_connect(self):
        if self.dev and self.dev.connected:
            self.disconnect()
        else:
            self.connect()

    def connect(self):
        sel = self.port_var.get()
        try:
            if sel == DEMO_PORT:
                self.sim = SimulatedPSM01()
                self.dev = PSM01(transport=self.sim.transport())
            else:
                self.dev = PSM01(port=sel.split()[0])
            self.dev.listeners.append(lambda item, val: self.events.put((item, val)))
            self.dev.open()
        except Exception as e:                       # noqa: BLE001
            self.dev = None
            messagebox.showerror(APP_TITLE, 'Connection failed:\n%s' % e)
            return
        self.conn_btn.configure(text='Disconnect')
        info = self.dev.identify()
        txt = '%s  HW %s  FW %s' % (info['model'], info['hw'], info['fw'])
        if info['rebuilt']:
            txt += '  (%s)' % info['rebuilt']
        self.status_var.set(txt)
        self.devinfo_var.set('Connected to ' + txt)
        self.log('connected: ' + txt)
        self.sync_from_device()

    def disconnect(self):
        self.stop_auto()
        if self.dev:
            self.dev.close()
        self.dev = None
        self.conn_btn.configure(text='Connect')
        self.status_var.set('not connected')
        self.log('disconnected')

    def sync_from_device(self):
        a = self.dev.refresh_all()
        if not a:
            return
        self.vset_var.set(round(a.vset, 2))
        self.iset_var.set(round(a.iset, 3))
        for g, (v, i) in enumerate(a.presets):
            self.preset_vars[g][0].set(round(v, 2))
            self.preset_vars[g][1].set(round(i, 3))
        for item, val in ((Item.OVP, a.ovp), (Item.OCP, a.ocp), (Item.OPP, a.opp), (Item.OTP, a.otp), (Item.LVP, a.lvp)):
            self.prot_vars[item].set(round(val, 3))
        self.bright_var.set(a.brightness)
        self.vol_var.set(a.volume)
        self.meter_on.set(bool(a.metering))

    # ------------------------------------------------------------- actions
    def toggle_output(self):
        if not self.dev:
            return
        self._do(self.dev.set_output, not bool(self.dev.get(Item.OUTPUT, 0)))

    def store_preset(self, g):
        vv, iv = self.preset_vars[g - 1]
        self._do(self.dev.set_preset, g, vv.get(), iv.get())

    def recall_preset(self, g):
        vv, iv = self.preset_vars[g - 1]
        self.vset_var.set(vv.get())
        self.iset_var.set(iv.get())
        self._do(lambda: (self.dev.set_voltage(vv.get()), self.dev.set_current(iv.get())))

    def reset_meter(self):
        self._do(lambda: (self.dev.set_metering(False), time.sleep(0.1), self.dev.set_metering(self.meter_on.get())))

    def toggle_record(self):
        if self.recording:
            self.recording[0].close()
            self.log('recording saved: %s' % self.recording[2])
            self.recording = None
            self.rec_btn.configure(text='Record CSV...')
            return
        path = filedialog.asksaveasfilename(defaultextension='.csv', filetypes=[('CSV', '*.csv')],
                                            initialfile=time.strftime('psm01_%Y%m%d_%H%M%S.csv'))
        if not path:
            return
        fh = open(path, 'w', newline='')
        w = csv.writer(fh)
        w.writerow(['time_s', 'unix_time', 'vout_V', 'iout_A', 'pout_W', 'vin_V', 'temp_C', 'mode', 'output', 'protection'])
        self.recording = (fh, w, path, time.time())
        self.rec_btn.configure(text='Stop recording')

    # ------------------------------------------------------------- automation
    def _auto_run(self, steps, label):
        if not self.dev or not self.dev.connected:
            messagebox.showwarning(APP_TITLE, 'Not connected')
            return
        self.stop_auto()
        self.auto_stop.clear()

        def worker():
            dev = self.dev
            try:
                for n, (v, i, dwell) in enumerate(steps, start=1):
                    if self.auto_stop.is_set():
                        break
                    dev.set_voltage(max(0.0, min(30.0, v)))
                    dev.set_current(max(0.0, min(5.1, i)))
                    if n == 1:
                        dev.set_output(True)
                    self.events.put(('auto', '%s step %d/%d: %.3f V %.3f A' % (label, n, len(steps), v, i)))
                    if self.auto_stop.wait(max(0.05, dwell)):
                        break
                dev.set_output(False)
                self.events.put(('auto', '%s finished' % label))
            except Exception as e:                   # noqa: BLE001
                self.events.put(('auto', 'error: %s' % e))
        self.auto_thread = threading.Thread(target=worker, daemon=True)
        self.auto_thread.start()

    def run_sweep(self):
        g = {k: v.get() for k, v in self.sw_vars.items()}
        if g['step'] <= 0:
            messagebox.showerror(APP_TITLE, 'step must be > 0')
            return
        n = int(abs(g['stop'] - g['start']) / g['step'] + 1e-6) + 1
        sgn = 1 if g['stop'] >= g['start'] else -1
        vals = [g['start'] + sgn * k * g['step'] for k in range(n)]
        if self.sw_kind.get() == 'voltage':
            steps = [(v, g['fixed'], g['dwell']) for v in vals]
        else:
            steps = [(g['fixed'], a, g['dwell']) for a in vals]
        self._auto_run(steps, '%s sweep' % self.sw_kind.get())

    def run_sequence(self):
        steps = []
        for vs in self.seq_rows:
            try:
                steps.append((float(vs[0].get()), float(vs[1].get()), float(vs[2].get())))
            except ValueError:
                continue
        if not steps:
            messagebox.showerror(APP_TITLE, 'sequence is empty')
            return
        self._auto_run(steps * max(1, self.seq_loops.get()), 'sequence')

    def stop_auto(self):
        self.auto_stop.set()

    # ------------------------------------------------------------- firmware
    def pick_firmware(self):
        p = filedialog.askopenfilename(filetypes=[('Firmware image', '*.bin'), ('All files', '*')])
        if p:
            self.fw_path.set(p)
            info = flasher.inspect_image(p)
            self.fw_info.set(info.summary())

    def _fw_worker(self, volume=None, use_device=True):
        path = self.fw_path.get()
        if not path:
            messagebox.showwarning(APP_TITLE, 'Select a firmware image first')
            return
        info = flasher.inspect_image(path)
        self.fw_info.set(info.summary())
        if not info.ok:
            messagebox.showerror(APP_TITLE, 'This file is not a valid PSM01 application image.')
            return
        if not messagebox.askyesno(APP_TITLE, 'Flash %s firmware %s?\n\nThe output will be switched off.'
                                   % (info.kind, info.version or '')):
            return
        dev = self.dev if (use_device and self.dev and self.dev.connected and self.sim is None) else None
        if use_device and dev is None and volume is None:
            if not messagebox.askokcancel(APP_TITLE, 'No device connected.\n\nHold the HOME button while plugging in '
                                          'the micro-USB cable, then press OK.  Waiting 60 s for the drive.'):
                return
        if dev:
            self.stop_auto()
            try:
                dev.set_output(False)
            except Exception:
                pass
            self.dev = None
            self.conn_btn.configure(text='Connect')
            self.status_var.set('updating firmware ...')

        def worker():
            logf = lambda m: self.events.put(('fw', m))
            try:
                flasher.flash(path, device=dev, volume=volume, log=logf)
                logf('done - reconnect when the device has restarted')
            except Exception as e:                   # noqa: BLE001
                logf('FAILED: %s' % e)
        self.flash_thread = threading.Thread(target=worker, daemon=True)
        self.flash_thread.start()

    def flash_auto(self):
        self._fw_worker()

    def flash_manual(self):
        vol = filedialog.askdirectory(title='Select the PSM01 bootloader drive')
        if vol:
            self._fw_worker(volume=vol, use_device=False)

    def boot_only(self):
        if not self.dev or not self.dev.connected or self.sim is not None:
            messagebox.showwarning(APP_TITLE, 'Connect to a real device first')
            return
        if messagebox.askyesno(APP_TITLE, 'Restart the PSM01 into its USB bootloader?'):
            self.dev.enter_bootloader()
            self.dev = None
            self.conn_btn.configure(text='Connect')
            self.status_var.set('bootloader - copy a .bin onto the new drive')
            self.log('device restarted into bootloader', self.fw_log)

    # ------------------------------------------------------------- periodic
    def _tick(self):
        try:
            while True:
                item, val = self.events.get_nowait()
                if item == 'fw':
                    self.log(val, self.fw_log)
                elif item == 'auto':
                    self.auto_var.set(val)
                elif item == -1:
                    self.log('device link lost')
                    self.disconnect()
        except queue.Empty:
            pass

        d = self.dev
        if d and d.connected:
            v, i, p = d.measurements()
            self.v_lbl.configure(text='%6.3f V' % v)
            self.i_lbl.configure(text='%6.4f A' % i)
            self.p_lbl.configure(text='%6.2f W' % p)
            out = bool(d.get(Item.OUTPUT, 0))
            prot = P.PROTECTION_NAMES.get(d.get(Item.PROTECTION, 0), '?')
            mode = P.MODE_NAMES.get(d.get(Item.MODE, 1), '?') if out else '--'
            self.info_var.set('Input   %6.2f V\nTemp    %6.1f °C\nMode    %s\nStatus  %s'
                              % (d.get(Item.VIN, 0.0), d.get(Item.TEMP, 0.0), mode, prot))
            self.meter_var.set('%.4f Ah   %.4f Wh' % (d.get(Item.CAPACITY, 0.0), d.get(Item.ENERGY, 0.0)))
            self.lim_var.set('limits: %.2f V / %.3f A' % (d.get(Item.MAX_V, 30.0), d.get(Item.MAX_I, 5.1)))
            self.out_btn.configure(text='OUTPUT ON' if out else 'OUTPUT OFF', style='On.TButton' if out else 'Off.TButton')
            now = time.time()
            self.plot.window = float(self.win_var.get())
            self.plot.add(now, v, i)
            if self.recording:
                fh, w, path, t0 = self.recording
                w.writerow(['%.3f' % (now - t0), '%.3f' % now, '%.4f' % v, '%.4f' % i, '%.4f' % p,
                            '%.3f' % d.get(Item.VIN, 0.0), '%.1f' % d.get(Item.TEMP, 0.0),
                            mode, int(out), prot])
            if int(now * 10) % 3 == 0:
                self.plot.redraw()
        self.after(100, self._tick)

    def on_close(self):
        self.stop_auto()
        if self.recording:
            self.recording[0].close()
        if self.dev:
            try:
                self.dev.close()
            except Exception:
                pass
        self.destroy()


def main():
    App().mainloop()


if __name__ == '__main__':
    main()
