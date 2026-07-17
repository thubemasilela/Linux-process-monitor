import subprocess
import tkinter as tk
from tkinter import scrolledtext, messagebox

PROC_FILE = "/proc/procmon"
CONTROL_PROGRAM = "./projectUserSpace"

def run_command(command):
    try:
        result = subprocess.run(
            command,
            text=True,
            capture_output=True,
            check=False
        )

        if result.stdout:
            output_box.insert(tk.END, result.stdout)

        if result.stderr:
            output_box.insert(tk.END, result.stderr)

        output_box.insert(tk.END, "\n")
        output_box.see(tk.END)

    except Exception as error:
        messagebox.showerror("Error", str(error))

def enable_monitoring():
    run_command([CONTROL_PROGRAM, "enable"])

def disable_monitoring():
    run_command([CONTROL_PROGRAM, "disable"])

def clear_data():
    run_command([CONTROL_PROGRAM, "clear"])

def refresh_output():
    output_box.delete("1.0", tk.END)

    try:
        with open(PROC_FILE, "r") as file:
            output_box.insert(tk.END, file.read())
    except Exception as error:
        output_box.insert(tk.END, "Failed to read /proc/procmon\n")
        output_box.insert(tk.END, str(error))

def run_short_process_test():
    run_command(["bash", "-c", "for i in {1..100}; do /bin/true; done"])
    refresh_output()

root = tk.Tk()
root.title("Kernel Monitoring Prototype")
root.geometry("900x600")

title_label = tk.Label(
    root,
    text="Lightweight Kernel-Level Process Monitoring Prototype",
    font=("Arial", 14, "bold")
)
title_label.pack(pady=10)

button_frame = tk.Frame(root)
button_frame.pack(pady=5)

enable_button = tk.Button(button_frame, text="Enable Monitoring", width=18, command=enable_monitoring)
enable_button.grid(row=0, column=0, padx=5, pady=5)

disable_button = tk.Button(button_frame, text="Disable Monitoring", width=18, command=disable_monitoring)
disable_button.grid(row=0, column=1, padx=5, pady=5)

clear_button = tk.Button(button_frame, text="Clear Data", width=18, command=clear_data)
clear_button.grid(row=0, column=2, padx=5, pady=5)

refresh_button = tk.Button(button_frame, text="Refresh Output", width=18, command=refresh_output)
refresh_button.grid(row=0, column=3, padx=5, pady=5)

test_button = tk.Button(root, text="Run Short-Lived Process Test", width=30, command=run_short_process_test)
test_button.pack(pady=5)

output_box = scrolledtext.ScrolledText(root, width=105, height=28)
output_box.pack(padx=10, pady=10)

refresh_output()

root.mainloop()