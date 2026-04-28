#!/usr/bin/env php-cgi
<!DOCTYPE html>
<html>
<head>
    <title>PHP CGI Test</title>
</head>
<body>
    <h2>PHP CGI Execution Successful!</h2>
    
    <h3>Received POST Data:</h3>
    <pre>
        <?php
        // Read raw POST data since the server might send URL-encoded or raw data.
        $raw_post_data = file_get_contents("php://input");
        echo htmlspecialchars($raw_post_data);
        ?>
    </pre>

    <h3>Received GET Data (Query String):</h3>
    <pre><?php echo htmlspecialchars($_SERVER['QUERY_STRING'] ?? ''); ?></pre>

    <h3>Environment Variables</h3>
    <table border="1">
        <tr><th>Key</th><th>Value</th></tr>
        <?php
        foreach ($_SERVER as $key => $value) {
            // Handle arrays gracefully to prevent Fatal TypeErrors
            $display_value = is_array($value) ? print_r($value, true) : (string)$value;
            echo "<tr><td>" . htmlspecialchars((string)$key) . "</td><td>" . htmlspecialchars($display_value) . "</td></tr>";
        }
        ?>
    </table>
</body>
</html>