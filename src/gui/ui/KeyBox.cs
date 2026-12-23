using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;

namespace Keel.Manager
{
    /// <summary>A button that shows a key and, once clicked, takes the next key or mouse button. Escape or leaving it changes nothing.</summary>
    public sealed class KeyBox : Button
    {
        public static readonly DependencyProperty KeyProperty = DependencyProperty.Register(nameof(Key), typeof(string), typeof(KeyBox),
            new FrameworkPropertyMetadata("", FrameworkPropertyMetadataOptions.BindsTwoWayByDefault, (d, e) => ((KeyBox)d).Write()));
        public string Key
        {
            get => (string)GetValue(KeyProperty);
            set => SetValue(KeyProperty, value);
        }

        bool listening;

        public KeyBox()
        {
            SetResourceReference(StyleProperty, typeof(Button));
            MinWidth = 180;
        }

        void Write()
        {
            Content = listening ? "Press a key\u2026 (Esc cancels)" : Keys.Show(Key);
            AutomationProperties.SetItemStatus(this, (string)Content);
        }
        void Listen(bool on)
        {
            listening = on;
            Write();
        }
        void Take(string? name)
        {
            if (name == null)
            {
                Content = "The game has no name for that key";
                return; // still listening
            }
            listening = false;
            if (Key == name) Write();
            else Key = name;
        }

        protected override void OnClick()
        {
            base.OnClick();
            Focus();
            Listen(true);
        }

        protected override void OnPreviewKeyDown(KeyEventArgs e)
        {
            if (!listening)
            {
                base.OnPreviewKeyDown(e);
                return;
            }
            e.Handled = true;
            if (e.IsRepeat) return; // Enter that started it, still held down
            var k = e.Key switch
            {
                System.Windows.Input.Key.System => e.SystemKey,
                System.Windows.Input.Key.ImeProcessed => e.ImeProcessedKey,
                System.Windows.Input.Key.DeadCharProcessed => e.DeadCharProcessedKey,
                _ => e.Key
            };
            if (k == System.Windows.Input.Key.Escape) Listen(false);
            else Take(Keys.Name(KeyInterop.VirtualKeyFromKey(k)));
        }

        protected override void OnPreviewMouseDown(MouseButtonEventArgs e)
        {
            if (!listening)
            {
                base.OnPreviewMouseDown(e);
                return;
            }
            e.Handled = true; // else it would count as a new click
            Take(e.ChangedButton switch
            {
                MouseButton.Left => "LeftMouseButton",
                MouseButton.Right => "RightMouseButton",
                MouseButton.Middle => "MiddleMouseButton",
                MouseButton.XButton1 => "ThumbMouseButton",
                _ => "ThumbMouseButton2"
            });
        }

        protected override void OnPreviewMouseWheel(MouseWheelEventArgs e)
        {
            if (listening)
            {
                e.Handled = true;
                Take(e.Delta > 0 ? "MouseScrollUp" : "MouseScrollDown");
            }
            else base.OnPreviewMouseWheel(e);
        }

        protected override void OnLostKeyboardFocus(KeyboardFocusChangedEventArgs e)
        {
            base.OnLostKeyboardFocus(e);
            if (listening) Listen(false);
        }
    }
}
