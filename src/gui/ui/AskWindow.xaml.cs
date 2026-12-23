using System.Windows;
using System.Windows.Automation;

namespace Keel.Manager
{
    /// <summary>One question. With careful set, Enter means no.</summary>
    public partial class AskWindow : Window
    {
        public AskWindow(string title, string text, string yes, bool careful)
        {
            InitializeComponent();
            Title = Heading.Text = title;
            Message.Text = text;
            Yes.Content = yes;
            if (!careful) Yes.Style = (Style)FindResource("Primary");
            Yes.IsDefault = !careful;
            AutomationProperties.SetHelpText(careful ? No : Yes, text); // read out together with the button that has the focus
            SourceInitialized += (s, e) => Theme.TitleBar(this);
            Loaded += (s, e) => (careful ? No : Yes).Focus();
        }
        void Agree(object sender, RoutedEventArgs e) => DialogResult = true;
    }
}
